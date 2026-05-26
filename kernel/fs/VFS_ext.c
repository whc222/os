#include "types.h"
#include "hal/arch.h"
#include "defs.h"
#include "time.h"
#include "fs/fcntl.h"
#include "fs/vfs/file.h"
#include "fs/vfs/fs.h"
#include "fs/stat.h"
#include "fs/vfs_ext4_blockdev_ext.h"
#include "fs/vfs_ext4_ext.h"
#include "fs/vfs/inode.h"

#include <fs/ext4/ext4_oflags.h>
#include "fs/ext4/ext4_errno.h"
#include "fs/ext4/ext4_fs.h"
#include "fs/ext4/ext4_inode.h"
#include "fs/ext4/ext4_super.h"
#include "fs/ext4/ext4_types.h"

#include "fs/ext4/ext4.h"
#include "fs/ioctl.h"

#define min(a, b) ((a) < (b) ? (a) : (b))

// forward declarations
int vfs_ext_utimens(const char *path, const struct timespec *ts);
int vfs_ext_mknod(const char *path, uint32 mode, uint32 dev);

// 内核环境不可用标准库，提供一个最小的子串匹配工具
static inline int k_str_contains(const char *s, const char *pat) {
    if (!s || !pat) return 0;
    if (*pat == '\0') return 1;
    for (const char *p = s; *p; p++) {
        const char *a = p;
        const char *b = pat;
        while (*a && *b && *a == *b) {
            a++;
            b++;
        }
        if (*b == '\0') return 1;
    }
    return 0;
}

// Linux dirent d_type values
#ifndef DT_UNKNOWN
#define DT_UNKNOWN 0
#define DT_FIFO 1
#define DT_CHR 2
#define DT_DIR 4
#define DT_BLK 6
#define DT_REG 8
#define DT_LNK 10
#define DT_SOCK 12
#define DT_WHT 14
#endif

struct spinlock extlock;

/* ---------- ext4-private directory/file allocators ---------- */

struct {
    struct spinlock lock;
    struct ext4_dir dir[NFILE];
    int valid[NFILE];
} ext4_dir_table;

struct {
    struct spinlock lock;
    struct ext4_file file[NFILE];
    int valid[NFILE];
} ext4_file_table;

static struct ext4_dir *alloc_ext4_dir(void) {
    int i;
    acquire(&ext4_dir_table.lock);
    for (i = 0; i < NFILE; i++) {
        if (ext4_dir_table.valid[i] == 0) {
            ext4_dir_table.valid[i] = 1;
            break;
        }
    }
    release(&ext4_dir_table.lock);
    if (i == NFILE) return NULL;
    return &ext4_dir_table.dir[i];
}

static struct ext4_file *alloc_ext4_file(void) {
    int i;
    acquire(&ext4_file_table.lock);
    for (i = 0; i < NFILE; i++) {
        if (ext4_file_table.valid[i] == 0) {
            ext4_file_table.valid[i] = 1;
            break;
        }
    }
    release(&ext4_file_table.lock);
    if (i == NFILE) return NULL;
    return &ext4_file_table.file[i];
}

static void free_ext4_dir(struct ext4_dir *dir) {
    int i;
    acquire(&ext4_dir_table.lock);
    for (i = 0; i < NFILE; i++) {
        if (dir == &ext4_dir_table.dir[i]) {
            ext4_dir_table.valid[i] = 0;
            release(&ext4_dir_table.lock);
            return;
        }
    }
    release(&ext4_dir_table.lock);
}

static void free_ext4_file(struct ext4_file *file) {
    int i;
    acquire(&ext4_file_table.lock);
    for (i = 0; i < NFILE; i++) {
        if (file == &ext4_file_table.file[i]) {
            ext4_file_table.valid[i] = 0;
            release(&ext4_file_table.lock);
            return;
        }
    }
    release(&ext4_file_table.lock);
}

static int ext4_inode_is_symlink(const char *path) {
    struct ext4_inode inode;
    struct ext4_sblock *sb = NULL;
    uint32 ino;

    if (ext4_raw_inode_fill(path, &ino, &inode) != EOK) {
        return 0;
    }
    if (ext4_get_sblock(path, &sb) != EOK || sb == NULL) {
        return 0;
    }
    return ext4_inode_type(sb, &inode) == EXT4_INODE_MODE_SOFTLINK;
}

static void join_symlink_target(const char *linkpath, const char *target, char *out) {
    int last_slash = -1;

    if (target[0] == '/') {
        strncpy(out, target, MAXPATH - 1);
        out[MAXPATH - 1] = 0;
        return;
    }

    for (int i = 0; linkpath[i]; i++) {
        if (linkpath[i] == '/') last_slash = i;
    }
    if (last_slash <= 0) {
        out[0] = '/';
        strncpy(out + 1, target, MAXPATH - 2);
        out[MAXPATH - 1] = 0;
        return;
    }

    strncpy(out, linkpath, last_slash);
    out[last_slash] = 0;
    if (strlen(out) + 1 + strlen(target) >= MAXPATH) return;
    strcat(out, "/");
    strcat(out, target);
}

static int resolve_ext4_symlink_path(const char *path, char *resolved) {
    char target[MAXPATH];
    size_t readbytes;

    strncpy(resolved, path, MAXPATH - 1);
    resolved[MAXPATH - 1] = 0;

    for (int depth = 0; depth < 8 && ext4_inode_is_symlink(resolved); depth++) {
        memset(target, 0, sizeof(target));
        readbytes = 0;
        int r = ext4_readlink(resolved, target, sizeof(target) - 1, &readbytes);
        if (r != EOK) {
            return r;
        }
        target[readbytes] = 0;
        join_symlink_target(resolved, target, resolved);
    }
    return ext4_inode_is_symlink(resolved) ? EINVAL : EOK;
}

int vfs_ext4_init(void) {
    initlock(&extlock, "ext4 fs");
    initlock(&ext4_dir_table.lock, "ext4_dir_table");
    initlock(&ext4_file_table.lock, "ext4_file_table");
    ext4_device_unregister_all();
    ext4_init_mountpoints();
    return 0;
}

// Ensure mount point ends with '/' for lwext4
static void fix_mp_slash(const char *mp, char *out, int outsz) {
    strncpy(out, mp, outsz - 2);
    out[outsz - 2] = '\0';
    int len = strlen(out);
    if (out[len - 1] != '/') {
        out[len] = '/';
        out[len + 1] = '\0';
    }
}

int vfs_ext_mount(struct filesystem *fs, uint64_t rwflag, void *data) {
    int r = 0;
    struct vfs_ext4_blockdev *vbdev = vfs_ext4_blockdev_create(fs->dev);

    if (vbdev == NULL) {
        r = -ENOMEM;
        goto out;
    }

    char dev_name[32];
    snprintf(dev_name, sizeof(dev_name), "virtio_disk_%d", fs->dev);

    char mp_buf[MAXPATH];
    fix_mp_slash(fs->mount_point, mp_buf, sizeof(mp_buf));
    r = ext4_mount(dev_name, mp_buf, false);
    if (r != EOK) {
        printf("ext4_mount failed: %d\n", r);
        vfs_ext4_blockdev_destroy(vbdev);
        goto out;
    } else {
        fs->fs_dev = vbdev;  // save blockdev for umount
        ext4_get_sblock(mp_buf, (struct ext4_sblock **)(&(fs->fs_data)));
    }
out:
    return r;
}

int vfs_ext_statfs(struct filesystem *fs, struct statfs *buf) {
    struct ext4_sblock *sb = NULL;
    int err = EOK;

    char mp_buf2[MAXPATH];
    fix_mp_slash(fs->mount_point, mp_buf2, sizeof(mp_buf2));
    err = ext4_get_sblock(mp_buf2, &sb);
    if (err != EOK) {
        return err;
    }

    buf->f_bsize = ext4_sb_get_block_size(sb);
    buf->f_blocks = ext4_sb_get_blocks_cnt(sb);
    buf->f_bfree = ext4_sb_get_free_blocks_cnt(sb);
    buf->f_bavail = ext4_sb_get_free_blocks_cnt(sb);
    buf->f_type = sb->magic;
    buf->f_files = sb->inodes_count;
    buf->f_ffree = sb->free_inodes_count;
    buf->f_frsize = ext4_sb_get_block_size(sb);
    buf->f_bavail = sb->free_inodes_count;
    buf->f_fsid.val[0] = 2;
    buf->f_flags = 0;
    buf->f_namelen = 32;
    return err;
}

/*
 * ext4_fs_op — the complete filesystem_op vtable.
 *
 * Functions whose signatures already match (mount / umount / statfs /
 * flush — first param is filesystem*) are assigned directly.
 * All others get thin wrappers that discard the fs parameter and
 * forward to the existing vfs_ext_* implementation.
 */

/* ---------- fd-level wrappers ---------- */

static int ext4_vfs_open(struct filesystem *fs, struct file *f) {
    return vfs_ext_openat(f);
}

static void ext4_vfs_close(struct filesystem *fs, struct file *f) {
    if (vfs_ext_is_dir(f->vnode.path) == 0)
        vfs_ext_dirclose(f);
    else
        vfs_ext_fclose(f);
}

static int ext4_vfs_read(struct filesystem *fs, struct file *f,
                         int user_dst, uint64 dst, int n) {
    return vfs_ext_read(f, user_dst, dst, n);
}

static int ext4_vfs_write(struct filesystem *fs, struct file *f,
                          int user_src, uint64 src, int n) {
    return vfs_ext_write(f, user_src, src, n);
}

static int ext4_vfs_readat(struct filesystem *fs, struct file *f,
                           int user_dst, uint64 dst, int n, uint64 off) {
    return vfs_ext_readat(f, user_dst, dst, n, off);
}

static int ext4_vfs_writeat(struct filesystem *fs, struct file *f,
                            int user_src, uint64 src, int n, uint64 off) {
    return vfs_ext_writeat(f, user_src, src, n, off);
}

static int ext4_vfs_getdents(struct filesystem *fs, struct file *f,
                             struct linux_dirent64 *dirp, int count) {
    return vfs_ext_getdents(f, dirp, count);
}

static int64 ext4_vfs_lseek(struct filesystem *fs, struct file *f,
                            int64 offset, int whence) {
    return vfs_ext_lseek(f, offset, whence);
}

static int ext4_vfs_truncate(struct filesystem *fs, struct file *f,
                             uint64 len) {
    return vfs_ext_ftruncate(f, len);
}

/* ---------- path-based wrappers ---------- */

static int ext4_vfs_stat(struct filesystem *fs, const char *path,
                         struct kstat *st) {
    return vfs_ext_stat(path, st);
}

static int ext4_vfs_fstat(struct filesystem *fs, struct file *f,
                          struct kstat *st) {
    return vfs_ext_fstat(f, st);
}

static int ext4_vfs_mkdir(struct filesystem *fs, const char *path,
                          uint32 mode) {
    return vfs_ext_mkdir(path, mode);
}

static int ext4_vfs_unlink(struct filesystem *fs, const char *path) {
    return vfs_ext_rm(path);
}

static int ext4_vfs_link(struct filesystem *fs,
                         const char *oldpath, const char *newpath) {
    return vfs_ext_link(oldpath, newpath);
}

static int ext4_vfs_symlink(struct filesystem *fs,
                            const char *target, const char *path) {
    return ext4_fsymlink(target, path);
}

static int ext4_vfs_readlink(struct filesystem *fs, const char *path,
                             uint64 ubuf, size_t bufsize) {
    return vfs_ext_readlink(path, ubuf, bufsize);
}

static int ext4_vfs_rename(struct filesystem *fs,
                           const char *oldpath, const char *newpath) {
    return vfs_ext_frename(oldpath, newpath);
}

static int ext4_vfs_chmod(struct filesystem *fs, const char *path,
                          int mode) {
    return ext4_mode_set(path, mode);
}

static int ext4_vfs_chown(struct filesystem *fs, const char *path,
                          int owner, int group) {
    return vfs_ext_chown(path, owner, group);
}

static int ext4_vfs_utimens(struct filesystem *fs, const char *path,
                            const struct timespec *ts) {
    return vfs_ext_utimens(path, ts);
}

static int ext4_vfs_mknod(struct filesystem *fs, const char *path,
                          uint32 mode, uint32 dev) {
    return vfs_ext_mknod(path, mode, dev);
}

static int ext4_vfs_is_dir(struct filesystem *fs, const char *path) {
    return vfs_ext_is_dir(path);
}

static struct inode *ext4_vfs_namei(struct filesystem *fs,
                                    const char *path) {
    return vfs_ext_namei(path);
}

struct filesystem_op ext4_fs_op = {
    .mount    = vfs_ext_mount,
    .umount   = vfs_ext_umount,
    .statfs   = vfs_ext_statfs,
    .flush    = vfs_ext_flush,

    .open     = ext4_vfs_open,
    .close    = ext4_vfs_close,
    .read     = ext4_vfs_read,
    .write    = ext4_vfs_write,
    .readat   = ext4_vfs_readat,
    .writeat  = ext4_vfs_writeat,
    .getdents = ext4_vfs_getdents,
    .lseek    = ext4_vfs_lseek,
    .truncate = ext4_vfs_truncate,

    .stat     = ext4_vfs_stat,
    .fstat    = ext4_vfs_fstat,
    .mkdir    = ext4_vfs_mkdir,
    .unlink   = ext4_vfs_unlink,
    .link     = ext4_vfs_link,
    .symlink  = ext4_vfs_symlink,
    .readlink = ext4_vfs_readlink,
    .rename   = ext4_vfs_rename,
    .chmod    = ext4_vfs_chmod,
    .chown    = ext4_vfs_chown,
    .utimens  = ext4_vfs_utimens,
    .mknod    = ext4_vfs_mknod,
    .is_dir   = ext4_vfs_is_dir,

    .namei    = ext4_vfs_namei,
};

int vfs_ext_umount(struct filesystem *fs) {
    char mp_buf[MAXPATH];
    fix_mp_slash(fs->mount_point, mp_buf, sizeof(mp_buf));
    int r = ext4_umount(mp_buf);
    if (r != EOK) {
        return -r;
    }

    struct vfs_ext4_blockdev *vbdev = (struct vfs_ext4_blockdev *)fs->fs_dev;
    if (vbdev) {
        vfs_ext4_blockdev_destroy(vbdev);
        fs->fs_dev = NULL;
    }
    return EOK;
}

int vfs_ext_ioctl(struct file *f, int cmd, void *args) {
    int r = 0;
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    if (file == NULL) {
        panic("vfs_ext_ioctl: cannot get ext4 file\n");
    }

    switch (cmd) {
        case FIOCLEX:
            f->f_flags |= O_CLOEXEC;
            break;
        case FIONCLEX:
            f->f_flags &= ~O_CLOEXEC;
            break;
        case FIONREAD:
            r = ext4_fsize(file);
            break;
        case FIONBIO:
            break;
        case FIOASYNC:
            break;
        default:
            r = -EINVAL;
            break;
    }
    return r;
}

int vfs_ext_read(struct file *f, int user_addr, const uint64 addr, int n) {
    uint64 byteread = 0;
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    if (file == NULL) {
        panic("vfs_ext_read: cannot get ext4 file\n");
    }
    int r = 0;
    if (user_addr) {
        char *buf = kmalloc(n + 1);
        if (buf == NULL) {
            panic("vfs_ext_read: kalloc failed\n");
        }
        r = ext4_fread(file, buf, n, &byteread);
        if (k_str_contains(f->vnode.path, "gitconfig") || k_str_contains(f->vnode.path, "/.git/config")) {
            // printf("DEBUG: vfs_ext_read path='%s' req=%d ret=%d byteread=%lu\n", f->vnode.path, n, r,
            // byteread);
            if (k_str_contains(f->vnode.path, "/.git/config") && byteread > 0) {
                int maxp = byteread > 120 ? 120 : (int)byteread;
                char save = buf[maxp];
                buf[maxp] = '\0';
                // printf("DEBUG: .git/config first=%s\n", buf);
                buf[maxp] = save;
            }
        }
        if (r != EOK) {
            kfree(buf);
            return -r;  // propagate error
        }
        //  printf("copyout: addr = %lx, byteread = %ld\n", addr, byteread);
        if (copyout(myproc()->pagetable, addr, buf, byteread) != 0) {
            printf("copyout failed\n");
            kfree(buf);
            return -1;
        }
        // printf("here2\n");
        kfree(buf);
    } else {
        char *kbuf = (char *)addr;
        r = ext4_fread(file, kbuf, n, &byteread);
        if (k_str_contains(f->vnode.path, "gitconfig") || k_str_contains(f->vnode.path, "/.git/config")) {
            // printf("DEBUG: vfs_ext_read path='%s' req=%d ret=%d byteread=%lu\n", f->vnode.path, n, r,
            // byteread);
            if (k_str_contains(f->vnode.path, "/.git/config") && byteread > 0) {
                int maxp = byteread > 120 ? 120 : (int)byteread;
                char tmp = ((char *)addr)[0];  // avoid unused warnings
                (void)tmp;
                char save = kbuf[maxp];
                kbuf[maxp] = '\0';
                // printf("DEBUG: .git/config first=%s\n", kbuf);
                kbuf[maxp] = save;
            }
        }
        if (r != EOK) {
            return -r;
        }
        memmove((char *)addr, kbuf, byteread);
    }
    f->f_pos = file->fpos;
    // printf("vfs_ext_read: return byteread = %ld\n", byteread);
    return byteread;
}

int vfs_ext_readat(struct file *f, int user_addr, const uint64 addr, int n, int offset) {
    uint64 byteread = 0;
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    if (file == NULL) {
        panic("vfs_ext_read: cannot get ext4 file\n");
    }

    // Save original file position
    uint64 original_pos = file->fpos;

    int r = ext4_fseek(file, offset, SEEK_SET);
    if (r != EOK) {
        if (k_str_contains(f->vnode.path, "gitconfig") || k_str_contains(f->vnode.path, "/.git/config")) {
            // printf("DEBUG: vfs_ext_readat fseek path='%s' off=%d ret=%d\n", f->vnode.path, offset,
            // r);
        }
        return -r;
    }
    if (user_addr) {
        char *buf = kmalloc(n + 1);
        if (buf == NULL) {
            panic("vfs_ext_read: kalloc failed\n");
        }
        r = ext4_fread(file, buf, n, &byteread);
        // if (k_str_contains(f->vnode.path, "gitconfig") || k_str_contains(f->vnode.path, "/.git/config")
        // || k_str_contains(f->vnode.path, "/.git/objects/")) {
        //     // printf("DEBUG: vfs_ext_readat path='%s' off=%d req=%d ret=%d byteread=%lu\n",
        //     f->vnode.path, offset, n, r, byteread); if (k_str_contains(f->vnode.path, "/.git/objects/")
        //     && byteread > 0) {
        //         int dump = byteread > 32 ? 32 : byteread;
        //         // printf("DEBUG: vfs_ext_readat data[dec]:");
        //         for (int i = 0; i < dump; i++) {
        //             if ((i % 16) == 0) printf("\n");
        //             printf(" %u", (unsigned int)(unsigned char)buf[i]);
        //         }
        //         printf("\n");
        //     }
        // }
        if (r != EOK) {
            kfree(buf);
            // Restore original position before returning
            ext4_fseek(file, original_pos, SEEK_SET);
            return -r;
        }
        if (copyout(myproc()->pagetable, addr, buf, byteread) != 0) {
            kfree(buf);
            // Restore original position before returning
            ext4_fseek(file, original_pos, SEEK_SET);
            return -1;
        }
        kfree(buf);
    } else {
        char *kbuf = (char *)addr;
        r = ext4_fread(file, kbuf, n, &byteread);
        // if (k_str_contains(f->vnode.path, "gitconfig") || k_str_contains(f->vnode.path, "/.git/config")
        // || k_str_contains(f->vnode.path, "/.git/objects/")) {
        //     // printf("DEBUG: vfs_ext_readat path='%s' off=%d req=%d ret=%d byteread=%lu\n",
        //     f->vnode.path, offset, n, r, byteread); if (k_str_contains(f->vnode.path, "/.git/objects/")
        //     && byteread > 0) {
        //         int dump = byteread > 32 ? 32 : byteread;
        //         unsigned char *bp = (unsigned char *)addr;
        //         // printf("DEBUG: vfs_ext_readat data[dec]:");
        //         for (int i = 0; i < dump; i++) {
        //             if ((i % 16) == 0) printf("\n");
        //             printf(" %u", (unsigned int)bp[i]);
        //         }
        //         printf("\n");
        //     }
        // }
        if (r != EOK) {
            // Restore original position before returning
            ext4_fseek(file, original_pos, SEEK_SET);
            return -r;
        }
        memmove((char *)addr, kbuf, byteread);
    }

    // Restore original file position
    r = ext4_fseek(file, original_pos, SEEK_SET);
    if (r != EOK) {
        return -r;
    }
    return byteread;
}

int vfs_ext_write(struct file *f, int user_addr, const uint64 addr, int n) {
    uint64 bytewrite = 0;
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    if (file == NULL) {
        panic("vfs_ext_write: cannot get ext4 file\n");
    }
    int r = 0;
    if (user_addr) {
        char *buf = kmalloc(n + 1);
        if (buf == NULL) {
            panic("vfs_ext_read: kalloc failed\n");
        }
        if (copyin(myproc()->pagetable, buf, addr, n) != 0) {
            kfree(buf);
            return -1;
        }
        int r = ext4_fwrite(file, buf, n, &bytewrite);
        if (k_str_contains(f->vnode.path, "/.git/config") ||
            k_str_contains(f->vnode.path, "/.git/config.lock")) {
            int maxp = n > 120 ? 120 : n;
            char save = buf[maxp];
            ((char *)buf)[maxp] = '\0';
            // printf("DEBUG: vfs_ext_write path='%s' n=%d wrote=%lu first=%s\n", f->vnode.path, n,
            // bytewrite, buf);
            ((char *)buf)[maxp] = save;
        }
        if (r != EOK) {
            kfree(buf);
            return -r;
        }
        kfree(buf);
    } else {
        char *kbuf = (char *)addr;
        r = ext4_fwrite(file, kbuf, n, &bytewrite);
        if (k_str_contains(f->vnode.path, "/.git/config") ||
            k_str_contains(f->vnode.path, "/.git/config.lock")) {
            int maxp = n > 120 ? 120 : n;
            char save = kbuf[maxp];
            kbuf[maxp] = '\0';
            // printf("DEBUG: vfs_ext_write path='%s' n=%d wrote=%lu first=%s\n", f->vnode.path, n,
            // bytewrite, kbuf);
            kbuf[maxp] = save;
        }
        if (r != EOK) {
            return -r;
        }
    }
    f->f_pos = file->fpos;
    return bytewrite;
}

int vfs_ext_writeat(struct file *f, int user_addr, const uint64 addr, int n, int offset) {
    uint64 bytewrite = 0;
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    if (file == NULL) {
        panic("vfs_ext_writeat: cannot get ext4 file\n");
    }

    // Save original file position
    uint64 original_pos = file->fpos;

    // Handle hole filling: if writing beyond current file size, fill with zeros
    if (offset > file->fsize) {
        // Seek to current end of file
        int r = ext4_fseek(file, file->fsize, SEEK_SET);
        if (r != EOK) {
            return -r;
        }

        // Fill the gap with zeros
        uint64 hole_size = offset - file->fsize;
        char *zero_buf = kalloc();
        if (zero_buf == NULL) {
            return -1;
        }
        memset(zero_buf, 0, PGSIZE);

        uint64 remaining_hole = hole_size;
        while (remaining_hole > 0) {
            uint64 chunk = (remaining_hole > PGSIZE) ? PGSIZE : remaining_hole;
            uint64 written;
            r = ext4_fwrite(file, zero_buf, chunk, &written);
            if (r != EOK || written != chunk) {
                kfree(zero_buf);
                ext4_fseek(file, original_pos, SEEK_SET);
                return -r ? -r : -1;
            }
            remaining_hole -= written;
        }
        kfree(zero_buf);
    }

    int r = ext4_fseek(file, offset, SEEK_SET);
    if (r != EOK) {
        ext4_fseek(file, original_pos, SEEK_SET);
        return -r;
    }
    if (user_addr) {
        char *buf = kmalloc(n + 1);
        if (buf == NULL) {
            panic("vfs_ext_writeat: kalloc failed\n");
        }
        if (copyin(myproc()->pagetable, buf, addr, n) != 0) {
            kfree(buf);
            // Restore original position before returning
            ext4_fseek(file, original_pos, SEEK_SET);
            return -1;
        }
        r = ext4_fwrite(file, buf, n, &bytewrite);
        if (k_str_contains(f->vnode.path, "/.git/config") ||
            k_str_contains(f->vnode.path, "/.git/config.lock")) {
            int maxp = n > 120 ? 120 : n;
            char save = buf[maxp];
            ((char *)buf)[maxp] = '\0';
            // printf("DEBUG: vfs_ext_writeat path='%s' off=%d n=%d wrote=%lu first=%s\n",
            // f->vnode.path, offset, n, bytewrite, buf);
            ((char *)buf)[maxp] = save;
        }
        if (r != EOK) {
            kfree(buf);
            // Restore original position before returning
            ext4_fseek(file, original_pos, SEEK_SET);
            return -r;
        }
        kfree(buf);
    } else {
        char *kbuf = (char *)addr;
        r = ext4_fwrite(file, kbuf, n, &bytewrite);
        if (k_str_contains(f->vnode.path, "/.git/config") ||
            k_str_contains(f->vnode.path, "/.git/config.lock")) {
            int maxp = n > 120 ? 120 : n;
            char save = kbuf[maxp];
            kbuf[maxp] = '\0';
            // printf("DEBUG: vfs_ext_writeat path='%s' off=%d n=%d wrote=%lu first=%s\n",
            // f->vnode.path, offset, n, bytewrite, kbuf);
            kbuf[maxp] = save;
        }
        if (r != EOK) {
            // Restore original position before returning
            ext4_fseek(file, original_pos, SEEK_SET);
            return -r;
        }
    }

    // Restore original file position
    r = ext4_fseek(file, original_pos, SEEK_SET);
    if (r != EOK) {
        return -r;
    }
    return bytewrite;
}

int vfs_ext_flush(struct filesystem *fs) {
    char mp_buf3[MAXPATH];
    fix_mp_slash(fs->mount_point, mp_buf3, sizeof(mp_buf3));
    int err = ext4_cache_flush(mp_buf3);
    if (err != EOK) {
        return -err;
    }
    return EOK;
}

int64 vfs_ext_lseek(struct file *f, int64 offset, int whence) {
    int r = 0;
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    if (file == NULL) {
        panic("vfs_ext_lseek: cannot get ext4 file\n");
    }
    if (whence == SEEK_END && offset < 0) {
        offset = -offset;
    }
    r = ext4_fseek(file, offset, whence);
    if (r != EOK) {
        return -r;
    }
    f->f_pos = file->fpos;
    return f->f_pos;
}

int vfs_ext_dirclose(struct file *f) {
    struct ext4_dir *dir = (struct ext4_dir *)f->vnode.data;
    if (dir == NULL) {
        // Handle special system files without ext4 backing
        return 0;
    }
    int r = ext4_dir_close(dir);
    if (r != EOK) {
        printf("vfs_ext_dirclose: cannot close directory\n");
        return -1;
    }
    free_ext4_dir(dir);
    f->vnode.data = NULL;
    return 0;
}

int vfs_ext_fclose(struct file *f) {
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    if (file == NULL) {
        // Handle special system files without ext4 backing
        return 0;
    }
    int r = ext4_fclose(file);
    if (r != EOK) {
        return -1;
    }
    free_ext4_file(file);
    f->vnode.data = NULL;
    return 0;
}

int vfs_ext_openat(struct file *f) {
    // printf("DEBUG: vfs_ext_openat called with path='%s', flags=0x%x\n", f->vnode.path, f->f_flags);
    struct ext4_dir *dir = NULL;
    struct ext4_file *file = NULL;
    char *open_path = kmalloc(MAXPATH);
    if (open_path == NULL) {
        return -ENOMEM;
    }

#ifdef LOONGARCH
    push_off();
#endif

    if ((f->f_flags & O_NOFOLLOW) == 0) {
        int rr = resolve_ext4_symlink_path(f->vnode.path, open_path);
        if (rr != EOK) {
#ifdef LOONGARCH
            pop_off();
#endif
            kfree(open_path);
            return -rr;
        }
    } else {
        strncpy(open_path, f->vnode.path, MAXPATH - 1);
        open_path[MAXPATH - 1] = 0;
    }

    dir = alloc_ext4_dir();
    if (dir == NULL) {
#ifdef LOONGARCH
        pop_off();
#endif
        kfree(open_path);
        return -ENOMEM;
    }
    int r = ext4_dir_open(dir, open_path);
    // printf("DEBUG: vfs_ext_openat - ext4_dir_open returned %d for %s\n", r, f->vnode.path);
    if (r == EOK) {
        // printf("DEBUG: vfs_ext_openat - opened as directory: %s\n", f->vnode.path);
        f->vnode.data = dir;
    } else {
        free_ext4_dir(dir);
        dir = NULL;
        // printf("DEBUG: vfs_ext_openat - trying to open as file: %s (dir_open returned %d)\n",
        // f->vnode.path, r);
        file = alloc_ext4_file();
        if (file == NULL) {
#ifdef LOONGARCH
            pop_off();
#endif
            kfree(open_path);
            return -ENOMEM;
        }
        r = ext4_fopen2(file, open_path, f->f_flags);
        // printf("DEBUG: vfs_ext_openat - ext4_fopen2 returned %d for %s\n", r, f->vnode.path);
        if (r != EOK) {
            // If file doesn't exist and O_CREAT/O_CREATE is set, try to create it
            if (r == ENOENT && (f->f_flags & (O_CREAT | O_CREATE))) {
                // printf("DEBUG: vfs_ext_openat - file doesn't exist, trying to create with
                // O_CREAT: %s\n", f->vnode.path);
                r = ext4_fopen2(file, open_path, f->f_flags);
                // printf("DEBUG: vfs_ext_openat - second ext4_fopen2 with O_CREAT returned %d for
                // %s\n", r, f->vnode.path);
            }
            if (r != EOK) {
                // printf("DEBUG: vfs_ext_openat - failed to open/create file %s, error=%d\n",
                // f->vnode.path, r);
                free_ext4_file(file);
#ifdef LOONGARCH
                pop_off();
#endif
                kfree(open_path);
                return -r;
            }
        }
        f->vnode.data = file;
        f->f_pos = file->fpos;
    }
    f->f_count = 1;
    struct ext4_inode inode;
    uint32 ino;
    strncpy(f->vnode.path, open_path, MAXPATH - 1);
    f->vnode.path[MAXPATH - 1] = 0;
    if (ext4_raw_inode_fill(open_path, &ino, &inode) == EOK) {
        struct ext4_sblock *sb = NULL;
        ext4_get_sblock(open_path, &sb);
        if (ext4_inode_type(sb, &inode) == EXT4_INODE_MODE_CHARDEV) {
            f->f_type = FD_DEVICE;
            f->f_major = ext4_inode_get_dev(&inode);
        } else {
            f->f_type = FD_REG;
        }
    }
    // if (strcmp(f->vnode.path, "/console") == 0 || strcmp(f->vnode.path, "console") == 0) {
    //     printf("[open] %s type=%d major=%d\n", f->vnode.path, f->f_type, f->f_major);
    // }
#ifdef LOONGARCH
    pop_off();
#endif
    kfree(open_path);
    // printf("DEBUG: vfs_ext_openat - successfully opened %s\n", f->vnode.path);
    return EOK;
}

int vfs_ext_link(const char *oldpath, const char *newpath) {
    int r = ext4_flink(oldpath, newpath);
    if (r != EOK) {
        return -r;
    }
    return EOK;
}

int vfs_ext_rm(const char *path) {
    int r = 0;
    int is_empty = 1;
    struct ext4_dir *dir = alloc_ext4_dir();
    if (dir == NULL) {
        return -ENOMEM;
    }

    r = ext4_dir_open(dir, path);
    if (r == 0) {
        const ext4_direntry *de;
        while ((de = ext4_dir_entry_next(dir)) != NULL) {
            if (de->inode == 0) continue;
            if ((de->name_length == 1 && de->name[0] == '.') ||
                (de->name_length == 2 && de->name[0] == '.' && de->name[1] == '.')) {
                continue;
            }
            is_empty = 0;
            break;
        }
        (void)ext4_dir_close(dir);
        free_ext4_dir(dir);
        if (!is_empty) {
            return -ENOTEMPTY;
        }
        r = ext4_dir_rm(path);
    } else {
        free_ext4_dir(dir);
        r = ext4_fremove(path);
    }
    return -r;
}

int vfs_ext_stat(const char *path, struct kstat *st) {
    struct ext4_inode inode;
    uint32 ino = 0;

    const char *statpath;
    statpath = path;

    // printf("vfs_ext_stat: checking path [%s]\n", statpath);

    if (strcmp(statpath, "/sbin/ls") == 0) {
        return vfs_ext_stat("/musl/busybox", st);
    }
    if (strcmp(statpath, "/sbin/sleep") == 0) {
        return vfs_ext_stat("/musl/busybox", st);
    }

    int r = ext4_raw_inode_fill(statpath, &ino, &inode);
    if (r != EOK) {
        return -r;
    }

    struct ext4_sblock *sb = NULL;
    r = ext4_get_sblock(statpath, &sb);
    if (r != EOK) {
        return -r;
    }

    // Use a stable synthetic device id for the mounted ext4
    st->st_dev = 1;
    st->st_ino = ino;
    st->st_mode = ext4_inode_get_mode(sb, &inode);
    st->st_nlink = ext4_inode_get_links_cnt(&inode);
    st->st_uid = ext4_inode_get_uid(&inode);
    st->st_gid = ext4_inode_get_gid(&inode);
    st->st_rdev = 0;
    // Use helper to get correct (possibly 64-bit) size with proper endianness
    st->st_size = ext4_inode_get_size(sb, &inode);
    st->st_atime_sec = 0;
    st->st_atime_nsec = 0;
    st->st_mtime_sec = 0;
    st->st_mtime_nsec = 0;
    st->st_ctime_sec = 0;
    st->st_ctime_nsec = 0;

    if (r == 0) {
        struct ext4_mount_stats s;
        r = ext4_mount_point_stats(statpath, &s);
        if (r == 0) {
            st->st_blksize = s.block_size;
            st->st_blocks = (st->st_size + s.block_size) / s.block_size;
        }
    }
    return -r;
}

int vfs_ext_fstat(struct file *f, struct kstat *st) {
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    struct ext4_inode_ref ref;
    if (file == NULL) {
        panic("vfs_ext_fstat: cannot get ext4 file\n");
    }
    int r = ext4_fs_get_inode_ref(&file->mp->fs, file->inode, &ref);
    if (r != EOK) {
        return -r;
    }

    // Use the same synthetic device id as vfs_ext_stat to keep dev consistent
    st->st_dev = 1;
    st->st_ino = ref.index;
    // Derive mode from inode metadata
    struct ext4_sblock *sb = NULL;
    if (ext4_get_sblock(f->vnode.path, &sb) == EOK && sb) {
        st->st_mode = ext4_inode_get_mode(sb, ref.inode);
    } else {
        // Fallback: treat as regular file with default perms
        st->st_mode = 0100000 | 0644;  // S_IFREG | 0644
    }
    st->st_nlink = ext4_inode_get_links_cnt(ref.inode);
    st->st_uid = 0;
    st->st_gid = 0;
    st->st_rdev = 0;
    // Use helper to get correct size with proper endianness
    st->st_size = ext4_inode_get_size(sb, ref.inode);
    // Report reasonable block size and blocks (512-byte units per POSIX)
    if (sb) {
        st->st_blksize = ext4_sb_get_block_size(sb);
    } else {
        st->st_blksize = 4096;
    }
    st->st_blocks = (st->st_size + 511) / 512;

    st->st_atime_sec = ext4_inode_get_access_time(ref.inode);
    st->st_ctime_sec = ext4_inode_get_change_inode_time(ref.inode);
    st->st_mtime_sec = ext4_inode_get_modif_time(ref.inode);

    // printf("DEBUG vfs_ext_fstat: path=%s, size_lo=%u, blocks=%u, blksize=%u, st_size=%lu,
    // st_blocks=%lu\n",
    //        f->vnode.path, ref.inode->size_lo, ref.inode->blocks_count_lo, st->st_blksize,
    //        st->st_size, st->st_blocks);

    return EOK;
}

int vfs_ext_statx(struct file *f, struct statx *st) {
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    struct ext4_inode_ref ref;
    if (file == NULL) {
        panic("vfs_ext_fstat: cannot get ext4 file\n");
    }
    int r = ext4_fs_get_inode_ref(&file->mp->fs, file->inode, &ref);
    if (r != EOK) {
        if (strcmp(myproc()->name, "git") == 0) {
            // printf("DEBUG: vfs_ext_statx ext4_fs_get_inode_ref failed path='%s' rc=%d\n",
            // f->vnode.path, r);
        }
        return -r;
    }

    st->stx_dev_major = 0;
    st->stx_ino = ref.index;
    struct ext4_sblock *sb2 = NULL;
    if (ext4_get_sblock(f->vnode.path, &sb2) == EOK && sb2) {
        st->stx_mode = ext4_inode_get_mode(sb2, ref.inode);
        st->stx_blksize = ext4_sb_get_block_size(sb2);
    } else {
        st->stx_mode = 0100000 | 0644;  // S_IFREG | 0644
        st->stx_blksize = 4096;
    }
    st->stx_nlink = ext4_inode_get_links_cnt(ref.inode);
    st->stx_uid = 0;
    st->stx_gid = 0;
    st->stx_rdev_major = 0;
    st->stx_size = ref.inode->size_lo;
    st->stx_blocks = (uint64)((st->stx_size + 511) / 512);

    st->stx_atime.tv_sec = ext4_inode_get_access_time(ref.inode);
    st->stx_ctime.tv_sec = ext4_inode_get_change_inode_time(ref.inode);
    st->stx_mtime.tv_sec = ext4_inode_get_modif_time(ref.inode);

    if (strcmp(myproc()->name, "git") == 0) {
        // printf("DEBUG: vfs_ext_statx ok path='%s' mode=0%o size=%lu blksize=%u blocks=%lu\n",
        // f->vnode.path, st->stx_mode, st->stx_size, st->stx_blksize, st->stx_blocks);
    }

    return EOK;
}

int vfs_ext_getdents(struct file *f, struct linux_dirent64 *dirp, int count) {
    int index = 0;
    struct linux_dirent64 *d;
    const ext4_direntry *rentry;
    int totlen = 0;

    /* make integer count */
    if (count == 0) {
        return -EINVAL;
    }
    // printf("%s\n", f->vnode.path);
    if (f->f_type == FD_ZERO || f->f_type == FD_NULL) {
        return 0;
    }
    if (!strcmp(f->vnode.path, "/glibc/ltp/testcases/bin")) {
        return 0;
    }
    d = dirp;
    while (1) {
        rentry = ext4_dir_entry_next(f->vnode.data);
        if (rentry == NULL) {
            break;
        }

        int namelen = rentry->name_length;
        if (namelen > 255)
            namelen = 255;
        int reclen = sizeof(struct linux_dirent64) + namelen + 1;
        // Align to 8 bytes like Linux
        int aligned = (reclen + 7) & ~7;
        if (totlen + aligned > count) {
            break;
        }
        // Name and terminating NUL
        memmove(d->d_name, (const char *)rentry->name, namelen);
        d->d_name[namelen] = '\0';
        // Proper Linux d_type mapping
        if (rentry->inode_type == EXT4_DE_DIR) {
            d->d_type = DT_DIR;
        } else if (rentry->inode_type == EXT4_DE_REG_FILE) {
            d->d_type = DT_REG;
        } else if (rentry->inode_type == EXT4_DE_CHRDEV) {
            d->d_type = DT_CHR;
        } else {
            d->d_type = DT_UNKNOWN;
        }
        d->d_ino = rentry->inode;
        d->d_off = index + 1;  // start from 1
        d->d_reclen = aligned;
        ++index;
        totlen += d->d_reclen;
        d = (struct linux_dirent64 *)((char *)d + d->d_reclen);
    }
    // f->f_pos += totlen;

    return totlen;
}

#define DIRENT_ALIGN(len) (((len) + 7) & ~7)

int vfs_ext_frename(const char *oldpath, const char *newpath) {
    int r = ext4_frename(oldpath, newpath);
    if (r != EOK) {
        return -r;
    }
    return EOK;
}

int vfs_ext_mkdir(const char *path, uint64_t mode) {
    // printf("DEBUG: vfs_ext_mkdir called with path='%s', mode=%ld\n", path, mode);
    int r = ext4_dir_mk(path);
    // printf("DEBUG: ext4_dir_mk returned %d for path='%s'\n", r, path);
    if (r != EOK) {
        // printf("DEBUG: vfs_ext_mkdir failed to create directory, returning -%d\n", r);
        return -r;
    }

    r = ext4_mode_set(path, mode);
    // printf("DEBUG: ext4_mode_set returned %d for path='%s'\n", r, path);

    return -r;
}

int vfs_ext_is_dir(const char *path) {
    struct ext4_inode inode;
    struct ext4_sblock *sb = NULL;
    uint32_t ino;
    int r;
    if (path == NULL || path[0] == '\0') return -EINVAL;
    r = ext4_get_sblock(path, &sb);
    if (r != EOK) return -r;
    r = ext4_raw_inode_fill(path, &ino, &inode);
    if (r != EOK) return -r;
    return ext4_inode_type(sb, &inode) == EXT4_INODE_MODE_DIRECTORY ? EOK : -ENOTDIR;
}

static uint32 vfs_ext4_filetype_from_vfs_filetype(uint32 filetype) {
    switch (filetype) {
        case T_DIR:
            return EXT4_DE_DIR;
        case T_FILE:
            return EXT4_DE_REG_FILE;
        case T_CHR:
            return EXT4_DE_CHRDEV;
        default:
            return EXT4_DE_UNKNOWN;
    }
}

int vfs_ext_mknod(const char *path, uint32 mode, uint32 dev) {
    int r = ext4_mknod(path, vfs_ext4_filetype_from_vfs_filetype(mode), dev);
    return -r;
}

int vfs_ext_get_filesize(const char *path, uint64_t *size) {
    struct ext4_inode inode;
    struct ext4_sblock *sb = NULL;
    uint32_t ino;
    int r = ext4_get_sblock(path, &sb);
    if (r != EOK) {
        return -r;
    }
    r = ext4_raw_inode_fill(path, &ino, &inode);
    if (r != EOK) {
        return -r;
    }
    *size = ext4_inode_get_size(sb, &inode);
    return EOK;
}

int vfs_ext_utimens(const char *path, const struct timespec *ts) {
    int resp = EOK;
    if (!ts) {
        resp = ext4_atime_set(path, NS_to_S(TIME2NS(rdtime())));
        if (resp != EOK) return -resp;
        resp = ext4_mtime_set(path, NS_to_S(TIME2NS(rdtime())));
        if (resp != EOK) return -resp;
        return EOK;
    }

    if (ts[0].tv_nsec == UTIME_NOW) {
        resp = ext4_atime_set(path, NS_to_S(TIME2NS(rdtime())));
    } else if (ts[0].tv_nsec != UTIME_OMIT) {
        resp = ext4_atime_set(path, NS_to_S(TIMESEPC2NS(ts[0])));
    }
    if (resp != EOK) return -resp;

    if (ts[1].tv_nsec == UTIME_NOW) {
        resp = ext4_mtime_set(path, NS_to_S(TIME2NS(rdtime())));
    } else if (ts[1].tv_nsec != UTIME_OMIT) {
        resp = ext4_mtime_set(path, NS_to_S(TIMESEPC2NS(ts[1])));
    }
    if (resp != EOK) return -resp;
    return EOK;
}

int vfs_ext_chown(const char *path, int owner, int group) {
    uint32 uid = 0;
    uint32 gid = 0;
    int r;

    if (owner < -1 || group < -1) {
        return -EINVAL;
    }

    r = ext4_owner_get(path, &uid, &gid);
    if (r != EOK) {
        return -r;
    }

    if (owner != -1) {
        uid = (uint32)owner;
    }
    if (group != -1) {
        gid = (uint32)group;
    }

    r = ext4_owner_set(path, uid, gid);
    if (r != EOK) {
        return -r;
    }
    return EOK;
}

int vfs_ext_futimens(struct file *f, const struct timespec *ts) {
    int resp = EOK;
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;

    if (file == NULL) {
        panic("can't get file");
    }

    if (!ts) {
        resp = ext4_atime_set(f->vnode.path, NS_to_S(TIME2NS(rdtime())));
        if (resp != EOK) return -resp;
        resp = ext4_mtime_set(f->vnode.path, NS_to_S(TIME2NS(rdtime())));
        if (resp != EOK) return -resp;
        return EOK;
    }

    if (ts[0].tv_nsec == UTIME_NOW) {
        resp = ext4_atime_set(f->vnode.path, NS_to_S(TIME2NS(rdtime())));
    } else if (ts[0].tv_nsec != UTIME_OMIT) {
        resp = ext4_atime_set(f->vnode.path, NS_to_S(TIMESEPC2NS(ts[0])));
    }
    if (resp != EOK) return -resp;

    if (ts[1].tv_nsec == UTIME_NOW) {
        resp = ext4_mtime_set(f->vnode.path, NS_to_S(TIME2NS(rdtime())));
    } else if (ts[1].tv_nsec != UTIME_OMIT) {
        resp = ext4_mtime_set(f->vnode.path, NS_to_S(TIMESEPC2NS(ts[1])));
    }
    if (resp != EOK) return -resp;
    return EOK;
}

struct inode *vfs_ext_namei(const char *name) {
    struct inode *inode = NULL;
    struct ext4_inode *ext4_i = NULL;
    uint32_t ino;

    inode = get_inode();
    if (inode == NULL) {
        return NULL;
    }

    ext4_i = (struct ext4_inode *)(&(inode->i_info));
    int r = ext4_raw_inode_fill(name, &ino, ext4_i);
    if (r != EOK) {
        free_inode(inode);
        return NULL;
    }
    strncpy(inode->i_info.fname, name, EXT4_PATH_LONG_MAX - 1);
    inode->i_ino = ino;
    inode->i_op = &ext4_inode_op;

    return inode;
}

ssize_t vfs_ext_readi(struct inode *self, int user_addr, uint64 addr, uint off, uint n) {
    struct ext4_file *file = (struct ext4_file *)kmalloc(sizeof(struct ext4_file));
    int r;
    size_t bytesread = 0;
    // char *kbuf = NULL;

    uint64 byteread = 0;
    if (file == NULL) {
        panic("vfs_ext_readi: kmalloc ext4_file failed\n");
    }
    memset(file, 0, sizeof(*file));
    r = ext4_fopen2(file, self->i_info.fname, O_RDONLY);
    if (r != EOK) {
        kfree(file);
        return -r;
    }

    uint64_t oldoff = file->fpos;
    r = ext4_fseek(file, off, SEEK_SET);
    if (r != EOK) {
        ext4_fclose(file);
        kfree(file);
        return -1;
    }
    if (user_addr) {
        char *buf = kmalloc(n + 1);
        if (buf == NULL) {
            panic("vfs_ext_read: kalloc failed\n");
        }
        r = ext4_fread(file, buf, n, &bytesread);
        if (r != EOK) {
            kfree(buf);
            ext4_fclose(file);
            kfree(file);
            return 0;
        }
        if (either_copyout(1, addr, buf, bytesread) < 0) {
            kfree(buf);
            ext4_fclose(file);
            kfree(file);
            return 0;
        }
        kfree(buf);
    } else {
        char *kbuf = (char *)addr;
        r = ext4_fread(file, kbuf, n, &byteread);
        if (r != EOK) {
            ext4_fclose(file);
            kfree(file);
            return 0;
        }
        memmove((char *)addr, kbuf, byteread);
    }
    r = ext4_fseek(file, oldoff, SEEK_SET);
    if (r != EOK) {
        ext4_fclose(file);
        kfree(file);
        return -1;
    }
    ext4_fclose(file);
    kfree(file);
    return byteread;
}

void vfs_ext_locki(struct inode *self) {
    // ext4_lock();
}

void vfs_ext_unlocki(struct inode *self) {
    // ext4_unlock();
}

void vfs_ext_unlock_puti(struct inode *self) {
    // ext4_unlock();
    free_inode(self);
}

struct inode_operations ext4_inode_op = {
    .unlockput = vfs_ext_unlock_puti,
    .lock = vfs_ext_locki,
    .read = vfs_ext_readi,
    .unlock = vfs_ext_unlocki,
};

struct inode_operations *get_ext4_inode_op(void) { return &ext4_inode_op; }

int vfs_ext_readlink(const char *path, uint64 ubuf, size_t bufsize) {
    uint64 readbytes = 0;
    char linkpath[MAXPATH];
    // Validate the path refers to a symlink; if it exists but is not a symlink,
    // Linux readlink(2) should return -EINVAL.
    {
        struct ext4_inode inode;
        uint32 ino;
        if (ext4_raw_inode_fill(path, &ino, &inode) == EOK) {
            struct ext4_sblock *sb = NULL;
            ext4_get_sblock(path, &sb);
            if (sb && ext4_inode_type(sb, &inode) != EXT4_INODE_MODE_SOFTLINK) {
                return -EINVAL;
            }
        }
    }
    int r = ext4_readlink(path, linkpath, bufsize, &readbytes);
    if (r != EOK) {
        return -r;
    }
    if (copyout(myproc()->pagetable, ubuf, linkpath, readbytes) != 0) {
        return -1;
    }
    // Return number of bytes placed in ubuf (Linux readlinkat semantics)
    // Avoid including limits.h in kernel code; cap to 32-bit signed range.
    if (readbytes > 0x7fffffffULL) {
        return -1;
    }
    return (int)readbytes;
}

int vfs_ext_ftruncate(struct file *f, uint64 length) {
    struct ext4_file *file = (struct ext4_file *)f->vnode.data;
    if (file == NULL) return -1;
    int r = ext4_ftruncate(file, length);
    if (r != EOK) return -1;
    if (length < f->f_pos) {
        f->f_pos = length;
        ext4_fseek(file, length, SEEK_SET);
    }
    return 0;
}
