#include "types.h"
#include "hal/arch.h"
#include "defs.h"
#include "param.h"
#include "lock/lock.h"
#include "fs/buf.h"
#include "fs/stat.h"
#include "fs/fcntl.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/file.h"
#include "fs/xv6fs.h"
#include "proc/proc.h"

// ============================================================
//  Helpers
// ============================================================

static struct spinlock xv6fs_lock;

#define IPB (XV6FS_BSIZE / sizeof(struct xv6fs_dinode))  // inodes per block
#define BPB (XV6FS_BSIZE * 8)  // bits per bitmap block

// Read superblock from device
static int xv6fs_read_sb(int dev, struct xv6fs_superblock *sb) {
    struct buf *bp = bread(dev, 0);
    if (!bp) return -1;
    memmove(sb, bp->data, sizeof(*sb));
    brelse(bp);
    return 0;
}

// Does block b contain inode i?
static inline int xv6fs_iblock(struct xv6fs_superblock *sb, uint16 inum) {
    return sb->inodestart + (inum - 1) / IPB;
}

static inline int xv6fs_ioffset(uint16 inum) {
    return ((inum - 1) % IPB) * sizeof(struct xv6fs_dinode);
}

// ============================================================
//  Block allocator
// ============================================================

static uint32 xv6fs_balloc(int dev, struct xv6fs_superblock *sb) {
    uint32 b, bi, m;
    struct buf *bp;
    uint32 nblocks = sb->size;

    for (b = sb->datastart; b < nblocks; b += BPB) {
        bp = bread(dev, sb->bmapstart + b / BPB);
        for (bi = 0; bi < BPB && b + bi < nblocks; bi++) {
            m = 1 << (bi % 8);
            if ((bp->data[bi / 8] & m) == 0) {  // free
                bp->data[bi / 8] |= m;
                bwrite(bp);
                brelse(bp);
                return b + bi;
            }
        }
        brelse(bp);
    }
    return 0;
}

static void xv6fs_bfree(int dev, struct xv6fs_superblock *sb, uint32 b) {
    struct buf *bp;
    int bi = b - sb->datastart;
    int m = 1 << (bi % 8);
    bp = bread(dev, sb->bmapstart + bi / BPB);
    if ((bp->data[bi / 8] & m) == 0) panic("xv6fs_bfree: double free");
    bp->data[bi / 8] &= ~m;
    bwrite(bp);
    brelse(bp);
}

// ============================================================
//  Inode read / write
// ============================================================

static void xv6fs_read_dinode(int dev, struct xv6fs_superblock *sb,
                               uint16 inum, struct xv6fs_dinode *dip) {
    struct buf *bp = bread(dev, xv6fs_iblock(sb, inum));
    memmove(dip, bp->data + xv6fs_ioffset(inum), sizeof(*dip));
    brelse(bp);
}

static void xv6fs_write_dinode(int dev, struct xv6fs_superblock *sb,
                                uint16 inum, struct xv6fs_dinode *dip) {
    struct buf *bp = bread(dev, xv6fs_iblock(sb, inum));
    memmove(bp->data + xv6fs_ioffset(inum), dip, sizeof(*dip));
    bwrite(bp);
    brelse(bp);
}

static void xv6fs_read_inode(struct xv6fs_inode *ip, int dev,
                              struct xv6fs_superblock *sb, uint16 inum) {
    ip->inum = inum;
    xv6fs_read_dinode(dev, sb, inum, &ip->dinode);
    ip->valid = 1;
}

// ============================================================
//  Inode allocator
// ============================================================

static uint16 xv6fs_ialloc(int dev, struct xv6fs_superblock *sb, uint16 type) {
    struct buf *bp;
    uint16 ino;
    struct xv6fs_dinode dip;

    for (ino = 1; ino < sb->ninodes; ino++) {
        bp = bread(dev, xv6fs_iblock(sb, ino));
        memmove(&dip, bp->data + xv6fs_ioffset(ino), sizeof(dip));
        if (dip.type == XV6FS_T_FREE) {
            memset(&dip, 0, sizeof(dip));
            dip.type  = type;
            dip.nlink = (type == XV6FS_T_DIR ? 2 : 1);
            dip.size  = 0;
            memmove(bp->data + xv6fs_ioffset(ino), &dip, sizeof(dip));
            bwrite(bp);
            brelse(bp);
            return ino;
        }
        brelse(bp);
    }
    return 0;
}

static void xv6fs_ifree(int dev, struct xv6fs_superblock *sb, uint16 inum) {
    struct xv6fs_dinode dip;
    xv6fs_read_dinode(dev, sb, inum, &dip);
    dip.type  = XV6FS_T_FREE;
    dip.nlink = 0;
    dip.size  = 0;
    memset(dip.addrs, 0, sizeof(dip.addrs));
    xv6fs_write_dinode(dev, sb, inum, &dip);
}

// ============================================================
//  Block mapping (bmap)
// ============================================================

static uint32 xv6fs_bmap(int dev, struct xv6fs_superblock *sb,
                          struct xv6fs_inode *ip, uint32 bn, int alloc) {
    uint32 addr, *a;
    struct buf *bp;

    if (bn < NDIRECT) {
        if ((addr = ip->dinode.addrs[bn]) == 0 && alloc) {
            addr = xv6fs_balloc(dev, sb);
            if (addr == 0) return 0;
            ip->dinode.addrs[bn] = addr;
        }
        return addr;
    }
    bn -= NDIRECT;

    if (bn < NINDIRECT) {
        if ((addr = ip->dinode.addrs[NDIRECT]) == 0 && alloc) {
            addr = xv6fs_balloc(dev, sb);
            if (addr == 0) return 0;
            ip->dinode.addrs[NDIRECT] = addr;
        }
        if (addr == 0) return 0;
        bp = bread(dev, addr);
        a  = (uint32 *)bp->data;
        if ((addr = a[bn]) == 0 && alloc) {
            addr = xv6fs_balloc(dev, sb);
            if (addr) {
                a[bn] = addr;
                bwrite(bp);
            }
        }
        brelse(bp);
        return addr;
    }
    return 0;
}

// Truncate inode: free all blocks
static void xv6fs_itrunc(int dev, struct xv6fs_superblock *sb,
                          struct xv6fs_inode *ip) {
    int i;
    struct buf *bp;
    uint32 *a;

    for (i = 0; i < NDIRECT; i++) {
        if (ip->dinode.addrs[i]) {
            xv6fs_bfree(dev, sb, ip->dinode.addrs[i]);
            ip->dinode.addrs[i] = 0;
        }
    }
    if (ip->dinode.addrs[NDIRECT]) {
        bp = bread(dev, ip->dinode.addrs[NDIRECT]);
        a  = (uint32 *)bp->data;
        for (i = 0; i < NINDIRECT; i++) {
            if (a[i]) xv6fs_bfree(dev, sb, a[i]);
        }
        brelse(bp);
        xv6fs_bfree(dev, sb, ip->dinode.addrs[NDIRECT]);
        ip->dinode.addrs[NDIRECT] = 0;
    }
    ip->dinode.size = 0;
}

// ============================================================
//  Directory operations
// ============================================================

static int xv6fs_dirlookup_buf(struct xv6fs_inode *dp,
    const char *name, int dev, struct xv6fs_superblock *sb, struct xv6fs_dirent *out) {
    int off;
    struct buf *bp;
    struct xv6fs_dirent *de;

    if (dp->dinode.type != XV6FS_T_DIR) return -1;

    for (off = 0; off < dp->dinode.size; off += sizeof(*de)) {
        uint32 blk = xv6fs_bmap(dev, sb, dp, off / XV6FS_BSIZE, 0);
        if (blk == 0) break;
        bp = bread(dev, blk);
        for (int i = 0; i < XV6FS_BSIZE; i += sizeof(*de)) {
            de = (struct xv6fs_dirent *)(bp->data + i);
            if (de->inum != 0 && strncmp(de->name, name, XV6FS_DIRSIZ) == 0) {
                memmove(out, de, sizeof(*de));
                brelse(bp);
                return 0;
            }
        }
        brelse(bp);
    }
    return -1;
}

static int xv6fs_dirlink(struct xv6fs_inode *dp, const char *name, uint16 inum,
                          int dev, struct xv6fs_superblock *sb) {
    struct xv6fs_dirent de_cached;
    struct buf *bp;
    struct xv6fs_dirent *de;
    int off;

    // Check if already exists
    if (xv6fs_dirlookup_buf(dp, name, dev, sb, &de_cached) == 0)
        return -1;

    // Find an empty dirent — scan all slots in all allocated blocks
    for (off = 0; off < dp->dinode.size + XV6FS_BSIZE; off += sizeof(*de)) {
        int bn = off / XV6FS_BSIZE;
        uint32 blk = xv6fs_bmap(dev, sb, dp, bn, 0);
        if (blk == 0) {
            if (off >= dp->dinode.size) {
                // Need a new block for this slot
                blk = xv6fs_bmap(dev, sb, dp, bn, 1);
                if (blk == 0) return -1;
                bp = bread(dev, blk);
                memset(bp->data, 0, XV6FS_BSIZE);
            } else {
                break;
            }
        } else {
            bp = bread(dev, blk);
        }
        int i = off % XV6FS_BSIZE;
        de = (struct xv6fs_dirent *)(bp->data + i);
        if (de->inum == 0) {
            de->inum = inum;
            strncpy(de->name, name, XV6FS_DIRSIZ);
            de->name[XV6FS_DIRSIZ - 1] = '\0';
            bwrite(bp);
            brelse(bp);
            if (off >= dp->dinode.size) dp->dinode.size = off + sizeof(*de);
            xv6fs_write_dinode(dev, sb, dp->inum, &dp->dinode);
            return 0;
        }
        brelse(bp);
    }
    return -1;  // no space
}

// xv6fs_namei: path → inode number
static uint16 xv6fs_namei(int dev, struct xv6fs_superblock *sb,
                           const char *path, int parent) {
    struct xv6fs_inode ip;
    uint16 next;

    if (*path == '/')
        xv6fs_read_inode(&ip, dev, sb, XV6FS_ROOT_INO);
    else
        return 0;

    while (*path == '/') path++;
    if (*path == '\0') return XV6FS_ROOT_INO;

    for (;;) {
        if (ip.dinode.type != XV6FS_T_DIR) return 0;

        // Extract next path component
        char name[XV6FS_DIRSIZ];
        const char *s = path;
        int i = 0;
        while (*s && *s != '/' && i < XV6FS_DIRSIZ - 1)
            name[i++] = *s++;
        name[i] = '\0';

        if (*s == '\0' && parent) {
            return ip.inum;  // parent = this inode
        }

        struct xv6fs_dirent de;
        if (xv6fs_dirlookup_buf(&ip, name, dev, sb, &de) < 0)
            return 0;
        next = de.inum;
        xv6fs_read_inode(&ip, dev, sb, next);

        while (*s == '/') s++;
        if (*s == '\0') return next;
        path = s;
    }
}

// ============================================================
//  VFS operations
// ============================================================

struct xv6fs_mount_data {
    int dev;
    struct xv6fs_superblock sb;
};

// Get mount data from filesystem's fs_data
static struct xv6fs_mount_data *xv6fs_get_md(struct filesystem *fs) {
    return (struct xv6fs_mount_data *)fs->fs_data;
}

static int xv6fs_mount(struct filesystem *fs, unsigned long rwflag, void *data) {
    struct xv6fs_mount_data *md = kalloc();
    if (!md) return -1;
    memset(md, 0, sizeof(*md));
    md->dev = fs->dev;

    if (xv6fs_read_sb(md->dev, &md->sb) < 0) {
        kfree(md);
        return -1;
    }
    if (md->sb.magic != XV6FS_MAGIC) {
        kfree(md);
        return -1;
    }

    // Init root directory if empty
    struct xv6fs_inode root;
    xv6fs_read_inode(&root, md->dev, &md->sb, XV6FS_ROOT_INO);
    if (root.dinode.size == 0) {
        uint32 blk = xv6fs_balloc(md->dev, &md->sb);
        if (blk == 0) { kfree(md); return -1; }
        struct buf *bp = bread(md->dev, blk);
        memset(bp->data, 0, XV6FS_BSIZE);
        struct xv6fs_dirent *de = (struct xv6fs_dirent *)bp->data;
        de->inum = XV6FS_ROOT_INO;
        strcpy(de->name, ".");
        de++;
        de->inum = XV6FS_ROOT_INO;
        strcpy(de->name, "..");
        bwrite(bp);
        brelse(bp);
        root.dinode.addrs[0] = blk;
        root.dinode.size    = 2 * sizeof(struct xv6fs_dirent);
        xv6fs_write_dinode(md->dev, &md->sb, XV6FS_ROOT_INO, &root.dinode);
    }

    fs->fs_data = md;
    return 0;
}

static int xv6fs_umount(struct filesystem *fs) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    if (md) kfree(md);
    fs->fs_data = 0;
    return 0;
}

static int xv6fs_statfs(struct filesystem *fs, struct statfs *buf) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    if (!md) return -1;
    memset(buf, 0, sizeof(*buf));
    buf->f_bsize   = XV6FS_BSIZE;
    buf->f_blocks  = md->sb.size;
    buf->f_files   = md->sb.ninodes;
    buf->f_namelen = XV6FS_DIRSIZ;
    buf->f_type    = XV6FS_MAGIC;
    return 0;
}

static int xv6fs_open(struct filesystem *fs, struct file *f) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    struct xv6fs_inode *ip = kalloc();
    if (!ip) return -1;
    memset(ip, 0, sizeof(*ip));

    // Try to look up existing file
    uint16 parent = xv6fs_namei(md->dev, &md->sb, f->vnode.path, 1);
    const char *name = f->vnode.path;
    for (const char *s = f->vnode.path; *s; s++)
        if (*s == '/') name = s + 1;
    uint16 ino = xv6fs_namei(md->dev, &md->sb, f->vnode.path, 0);

    if (ino == 0 && (f->f_flags & O_CREAT)) {
        // Create new file
        ino = xv6fs_ialloc(md->dev, &md->sb, XV6FS_T_FILE);
        if (ino == 0) { kfree(ip); return -1; }
        // Link into parent directory
        if (parent != 0) {
            struct xv6fs_inode pip;
            xv6fs_read_inode(&pip, md->dev, &md->sb, parent);
            xv6fs_dirlink(&pip, name, ino, md->dev, &md->sb);
        }
    }
    if (ino == 0) { kfree(ip); return -1; }

    xv6fs_read_inode(ip, md->dev, &md->sb, ino);
    if (ip->dinode.type == XV6FS_T_FREE) { kfree(ip); return -1; }
    f->vnode.data = ip;
    f->vnode.type = (ip->dinode.type == XV6FS_T_DIR) ? 4 : 8;
    return 0;
}

static void xv6fs_close(struct filesystem *fs, struct file *f) {
    struct xv6fs_inode *ip = (struct xv6fs_inode *)f->vnode.data;
    if (ip) {
        struct xv6fs_mount_data *md = xv6fs_get_md(fs);
        xv6fs_write_dinode(md->dev, &md->sb, ip->inum, &ip->dinode);
        kfree(ip);
        f->vnode.data = 0;
    }
}

static int xv6fs_read(struct filesystem *fs, struct file *f,
                      int user_dst, uint64 dst, int n) {
    struct xv6fs_inode *ip = f->vnode.data;
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    if (!ip || ip->dinode.type == XV6FS_T_FREE) return -1;
    if (f->f_pos > ip->dinode.size) return 0;
    if (f->f_pos + n > ip->dinode.size) n = ip->dinode.size - f->f_pos;
    if (n <= 0) return 0;

    int total = 0;
    char buf[XV6FS_BSIZE];
    while (total < n) {
        uint32 blk = xv6fs_bmap(md->dev, &md->sb, ip, f->f_pos / XV6FS_BSIZE, 0);
        if (blk == 0) break;
        struct buf *bp = bread(md->dev, blk);
        int off   = f->f_pos % XV6FS_BSIZE;
        int chunk = n - total;
        if (chunk > XV6FS_BSIZE - off) chunk = XV6FS_BSIZE - off;
        memmove(buf, bp->data + off, chunk);
        brelse(bp);
        if (user_dst) {
            if (copyout(myproc()->pagetable, dst + total, buf, chunk) < 0) break;
        } else {
            memmove((void *)(dst + total), buf, chunk);
        }
        total    += chunk;
        f->f_pos += chunk;
    }
    return total;
}

static int xv6fs_write(struct filesystem *fs, struct file *f,
                       int user_src, uint64 src, int n) {
    struct xv6fs_inode *ip = f->vnode.data;
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    if (!ip || ip->dinode.type == XV6FS_T_FREE) return -1;

    int total = 0;
    char buf[XV6FS_BSIZE];
    while (total < n) {
        uint32 blk = xv6fs_bmap(md->dev, &md->sb, ip, f->f_pos / XV6FS_BSIZE, 1);
        if (blk == 0) break;
        struct buf *bp = bread(md->dev, blk);
        int off   = f->f_pos % XV6FS_BSIZE;
        int chunk = n - total;
        if (chunk > XV6FS_BSIZE - off) chunk = XV6FS_BSIZE - off;
        if (user_src) {
            if (copyin(myproc()->pagetable, buf, src + total, chunk) < 0) { brelse(bp); break; }
        } else {
            memmove(buf, (void *)(src + total), chunk);
        }
        memmove(bp->data + off, buf, chunk);
        bwrite(bp);
        brelse(bp);
        total    += chunk;
        f->f_pos += chunk;
    }
    if (f->f_pos > ip->dinode.size) ip->dinode.size = f->f_pos;
    xv6fs_write_dinode(md->dev, &md->sb, ip->inum, &ip->dinode);
    return total;
}

static int xv6fs_readat(struct filesystem *fs, struct file *f,
                        int user_dst, uint64 dst, int n, uint64 off) {
    uint64 old = f->f_pos;
    f->f_pos = off;
    int r = xv6fs_read(fs, f, user_dst, dst, n);
    f->f_pos = old;
    return r;
}

static int xv6fs_writeat(struct filesystem *fs, struct file *f,
                         int user_src, uint64 src, int n, uint64 off) {
    uint64 old = f->f_pos;
    f->f_pos = off;
    int r = xv6fs_write(fs, f, user_src, src, n);
    f->f_pos = old;
    return r;
}

static int xv6fs_getdents(struct filesystem *fs, struct file *f,
                          struct linux_dirent64 *dirp, int count) {
    struct xv6fs_inode *ip = f->vnode.data;
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    if (!ip || ip->dinode.type != XV6FS_T_DIR) return -1;

    int total = 0;
    char buf[XV6FS_BSIZE];
    while (f->f_pos < ip->dinode.size && total + sizeof(struct linux_dirent64) + XV6FS_DIRSIZ < count) {
        uint32 blk = xv6fs_bmap(md->dev, &md->sb, ip, f->f_pos / XV6FS_BSIZE, 0);
        if (blk == 0) break;
        struct buf *bp = bread(md->dev, blk);
        struct xv6fs_dirent *de;
        while (f->f_pos < ip->dinode.size) {
            int i = f->f_pos % XV6FS_BSIZE;
            if (i + sizeof(*de) > XV6FS_BSIZE) break;
            de = (struct xv6fs_dirent *)(bp->data + i);
            f->f_pos += sizeof(*de);
            if (de->inum == 0) continue;
            struct linux_dirent64 *d = (struct linux_dirent64 *)((char *)dirp + total);
            d->d_ino = de->inum;
            d->d_off = f->f_pos;
            d->d_type = 0;
            strncpy(d->d_name, de->name, XV6FS_DIRSIZ);
            d->d_name[XV6FS_DIRSIZ] = '\0';
            d->d_reclen = sizeof(*d) + strlen(d->d_name) + 1;
            d->d_reclen = (d->d_reclen + 7) & ~7;  // align to 8
            if (total + d->d_reclen > count) {
                f->f_pos -= sizeof(*de);
                brelse(bp);
                return total;
            }
            total += d->d_reclen;
        }
        brelse(bp);
    }
    return total;
}

static int64 xv6fs_lseek(struct filesystem *fs, struct file *f,
                         int64 offset, int whence) {
    struct xv6fs_inode *ip = f->vnode.data;
    if (!ip) return -1;
    if (whence == 0) f->f_pos = offset;
    else if (whence == 1) f->f_pos += offset;
    else if (whence == 2) f->f_pos = ip->dinode.size + offset;
    if (f->f_pos < 0) f->f_pos = 0;
    return f->f_pos;
}

static int xv6fs_truncate(struct filesystem *fs, struct file *f, uint64 len) {
    struct xv6fs_inode *ip = f->vnode.data;
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    if (!ip) return -1;
    if (ip->dinode.size > len) {
        // Free blocks beyond len — simplified: just truncate to zero first
        xv6fs_itrunc(md->dev, &md->sb, ip);
    }
    ip->dinode.size = len;
    return 0;
}

static int xv6fs_stat(struct filesystem *fs, const char *path, struct kstat *st) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    uint16 inum = xv6fs_namei(md->dev, &md->sb, path, 0);
    if (inum == 0) return -1;
    struct xv6fs_inode ip;
    xv6fs_read_inode(&ip, md->dev, &md->sb, inum);
    memset(st, 0, sizeof(*st));
    st->st_dev  = md->dev;
    st->st_ino  = inum;
    st->st_mode = ip.dinode.type << 12;
    st->st_nlink = ip.dinode.nlink;
    st->st_size = ip.dinode.size;
    return 0;
}

static int xv6fs_fstat(struct filesystem *fs, struct file *f, struct kstat *st) {
    struct xv6fs_inode *ip = f->vnode.data;
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    if (!ip) return -1;
    memset(st, 0, sizeof(*st));
    st->st_dev  = md->dev;
    st->st_ino  = ip->inum;
    st->st_mode = ip->dinode.type << 12;
    st->st_nlink = ip->dinode.nlink;
    st->st_size = ip->dinode.size;
    return 0;
}

static int xv6fs_mkdir(struct filesystem *fs, const char *path, uint32 mode) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    uint16 ip_num = xv6fs_ialloc(md->dev, &md->sb, XV6FS_T_DIR);
    if (ip_num == 0) return -1;

    // Create "." and ".." entries
    struct buf *bp = bread(md->dev, xv6fs_balloc(md->dev, &md->sb));
    memset(bp->data, 0, XV6FS_BSIZE);
    struct xv6fs_dirent *de = (struct xv6fs_dirent *)bp->data;
    de->inum = ip_num;
    strcpy(de->name, ".");
    de++;
    de->inum = XV6FS_ROOT_INO;
    strcpy(de->name, "..");
    bwrite(bp);
    brelse(bp);

    // Link into parent
    uint16 parent = xv6fs_namei(md->dev, &md->sb, path, 1);
    if (parent == 0) return -1;
    struct xv6fs_inode ip;
    xv6fs_read_inode(&ip, md->dev, &md->sb, parent);
    // Extract last component
    const char *name = path;
    for (const char *s = path; *s; s++)
        if (*s == '/') name = s + 1;
    xv6fs_dirlink(&ip, name, ip_num, md->dev, &md->sb);
    return 0;
}

static int xv6fs_unlink(struct filesystem *fs, const char *path) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    uint16 parent = xv6fs_namei(md->dev, &md->sb, path, 1);
    if (parent == 0) return -1;
    struct xv6fs_inode ip;
    xv6fs_read_inode(&ip, md->dev, &md->sb, parent);
    // Extract last component
    const char *name = path;
    for (const char *s = path; *s; s++)
        if (*s == '/') name = s + 1;

    struct xv6fs_dirent de;
    if (xv6fs_dirlookup_buf(&ip, name, md->dev, &md->sb, &de) < 0) return -1;

    // Clear the dirent in the parent directory
    for (int off = 0; off < ip.dinode.size; off += sizeof(struct xv6fs_dirent)) {
        uint32 blk = xv6fs_bmap(md->dev, &md->sb, &ip, off / XV6FS_BSIZE, 0);
        if (blk == 0) break;
        struct buf *bp = bread(md->dev, blk);
        struct xv6fs_dirent *entries = (struct xv6fs_dirent *)bp->data;
        for (int i = 0; i < XV6FS_BSIZE; i += sizeof(struct xv6fs_dirent)) {
            if (entries[i / sizeof(struct xv6fs_dirent)].inum == de.inum &&
                strncmp(entries[i / sizeof(struct xv6fs_dirent)].name, name, XV6FS_DIRSIZ) == 0) {
                entries[i / sizeof(struct xv6fs_dirent)].inum = 0;
                memset(entries[i / sizeof(struct xv6fs_dirent)].name, 0, XV6FS_DIRSIZ);
                bwrite(bp);
                brelse(bp);
                xv6fs_ifree(md->dev, &md->sb, de.inum);
                return 0;
            }
        }
        brelse(bp);
    }
    return -1;
}

static int xv6fs_link(struct filesystem *fs, const char *oldpath,
                      const char *newpath) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    uint16 ino = xv6fs_namei(md->dev, &md->sb, oldpath, 0);
    if (ino == 0) return -1;
    uint16 parent = xv6fs_namei(md->dev, &md->sb, newpath, 1);
    if (parent == 0) return -1;
    struct xv6fs_inode ip;
    xv6fs_read_inode(&ip, md->dev, &md->sb, parent);
    const char *name = newpath;
    for (const char *s = newpath; *s; s++)
        if (*s == '/') name = s + 1;
    return xv6fs_dirlink(&ip, name, ino, md->dev, &md->sb);
}

static int xv6fs_rename(struct filesystem *fs, const char *oldpath,
                        const char *newpath) {
    // Simple: link + unlink
    if (xv6fs_link(fs, oldpath, newpath) < 0) return -1;
    if (xv6fs_unlink(fs, oldpath) < 0) {
        xv6fs_unlink(fs, newpath);  // rollback
        return -1;
    }
    return 0;
}

static int xv6fs_mknod(struct filesystem *fs, const char *path,
                       uint32 mode, uint32 dev) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    uint16 ino = xv6fs_ialloc(md->dev, &md->sb, XV6FS_T_DEVICE);
    if (ino == 0) return -1;
    uint16 parent = xv6fs_namei(md->dev, &md->sb, path, 1);
    if (parent == 0) return -1;
    struct xv6fs_inode ip;
    xv6fs_read_inode(&ip, md->dev, &md->sb, parent);
    const char *name = path;
    for (const char *s = path; *s; s++)
        if (*s == '/') name = s + 1;
    struct xv6fs_inode dev_ino;
    xv6fs_read_inode(&dev_ino, md->dev, &md->sb, ino);
    dev_ino.dinode.addrs[0] = dev;  // store major/minor
    return xv6fs_dirlink(&ip, name, ino, md->dev, &md->sb);
}

static int xv6fs_is_dir(struct filesystem *fs, const char *path) {
    struct xv6fs_mount_data *md = xv6fs_get_md(fs);
    uint16 ino = xv6fs_namei(md->dev, &md->sb, path, 0);
    if (ino == 0) return 1;  // not found
    struct xv6fs_inode ip;
    xv6fs_read_inode(&ip, md->dev, &md->sb, ino);
    return (ip.dinode.type == XV6FS_T_DIR) ? 0 : 1;
}

static struct inode *xv6fs_vfs_namei(struct filesystem *fs, const char *path) {
    // Used by VFS layer — return NULL for now, the wrapper handles it
    return 0;
}

struct filesystem_op xv6fs_op = {
    .mount    = xv6fs_mount,
    .umount   = xv6fs_umount,
    .statfs   = xv6fs_statfs,
    .open     = xv6fs_open,
    .close    = xv6fs_close,
    .read     = xv6fs_read,
    .write    = xv6fs_write,
    .readat   = xv6fs_readat,
    .writeat  = xv6fs_writeat,
    .getdents = xv6fs_getdents,
    .lseek    = xv6fs_lseek,
    .truncate = xv6fs_truncate,
    .stat     = xv6fs_stat,
    .fstat    = xv6fs_fstat,
    .mkdir    = xv6fs_mkdir,
    .unlink   = xv6fs_unlink,
    .link     = xv6fs_link,
    .rename   = xv6fs_rename,
    .mknod    = xv6fs_mknod,
    .is_dir   = xv6fs_is_dir,
    .namei    = xv6fs_vfs_namei,
};
