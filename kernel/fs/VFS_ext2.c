// ext2 filesystem — reuses lwext4 via ext4 ops, with superblock validation
#include "types.h"
#include "defs.h"
#include "fs/vfs/fs.h"
#include "fs/vfs_ext4_ext.h"
#include "fs/ext4/ext4.h"
#include "fs/ext4/ext4_super.h"
#include "fs/ext4/ext4_errno.h"

// not in vfs_ext4_ext.h yet
extern int vfs_ext_statfs(struct filesystem *fs, struct statfs *buf);

// ext2 uses the same lwext4 backend — just validate on mount
static int ext2_mount(struct filesystem *fs, unsigned long rwflag, void *data) {
    // Use the ext4 mount, then verify it's actually ext2
    int ret = vfs_ext_mount(fs, rwflag, data);
    if (ret != 0) return ret;

    struct ext4_sblock *sb = NULL;
    ret = ext4_get_sblock(fs->mount_point, &sb);
    if (ret != EOK) return -1;

    // ext2: no extents, no flex_bg, no 64bit, no journal recovery
    if (sb->features_incompatible & (EXT4_FINCOM_EXTENTS | EXT4_FINCOM_FLEX_BG |
                                     EXT4_FINCOM_64BIT | EXT4_FINCOM_RECOVER))
        return -1;

    return 0;
}

static int ext2_umount(struct filesystem *fs) {
    return vfs_ext_umount(fs);
}

static int ext2_flush(struct filesystem *fs) {
    return vfs_ext_flush(fs);
}

// Forward remaining ops from ext4
#define EXT2_WRAP(name) \
    static int ext2_##name(struct filesystem *fs, struct file *f,          \
                           int flag, uint64 addr, int n) {                  \
        return vfs_ext_##name(f, flag, addr, n);                           \
    }
#define EXT2_WRAP_OFF(name) \
    static int ext2_##name(struct filesystem *fs, struct file *f,          \
                           int flag, uint64 addr, int n, uint64 off) {      \
        return vfs_ext_##name(f, flag, addr, n, off);                      \
    }

EXT2_WRAP(read)
EXT2_WRAP(write)
EXT2_WRAP_OFF(readat)
EXT2_WRAP_OFF(writeat)

static int64 ext2_lseek(struct filesystem *fs, struct file *f,
                        int64 offset, int whence) {
    return vfs_ext_lseek(f, (int)offset, whence);
}

static int ext2_truncate(struct filesystem *fs, struct file *f, uint64 len) {
    return vfs_ext_ftruncate(f, len);
}

static int ext2_open(struct filesystem *fs, struct file *f) {
    return vfs_ext_openat(f);
}

static void ext2_close(struct filesystem *fs, struct file *f) {
    if (vfs_ext_is_dir(f->vnode.path) == 0)
        vfs_ext_dirclose(f);
    else
        vfs_ext_fclose(f);
}

static int ext2_getdents(struct filesystem *fs, struct file *f,
                         struct linux_dirent64 *dirp, int count) {
    return vfs_ext_getdents(f, dirp, count);
}

static int ext2_stat(struct filesystem *fs, const char *path, struct kstat *st) {
    return vfs_ext_stat(path, st);
}

static int ext2_fstat(struct filesystem *fs, struct file *f, struct kstat *st) {
    return vfs_ext_fstat(f, st);
}

static int ext2_mkdir(struct filesystem *fs, const char *path, uint32 mode) {
    return vfs_ext_mkdir(path, mode);
}

static int ext2_unlink(struct filesystem *fs, const char *path) {
    return vfs_ext_rm(path);
}

static int ext2_link(struct filesystem *fs, const char *old, const char *new) {
    return vfs_ext_link(old, new);
}

static int ext2_symlink(struct filesystem *fs, const char *target,
                        const char *path) {
    return ext4_fsymlink(target, path);
}

static int ext2_readlink(struct filesystem *fs, const char *path,
                         uint64 ubuf, size_t bufsize) {
    return vfs_ext_readlink(path, ubuf, bufsize);
}

static int ext2_rename(struct filesystem *fs, const char *old, const char *new) {
    return vfs_ext_frename(old, new);
}

static int ext2_is_dir(struct filesystem *fs, const char *path) {
    return vfs_ext_is_dir(path);
}

static struct inode *ext2_namei(struct filesystem *fs, const char *path) {
    return vfs_ext_namei(path);
}

static int ext2_mknod(struct filesystem *fs, const char *path,
                      uint32 mode, uint32 dev) {
    return vfs_ext_mknod(path, mode, dev);
}

static int ext2_statfs(struct filesystem *fs, struct statfs *buf) {
    return vfs_ext_statfs(fs, buf);
}

struct filesystem_op ext2_fs_op = {
    .mount    = ext2_mount,
    .umount   = ext2_umount,
    .statfs   = ext2_statfs,
    .flush    = ext2_flush,
    .open     = ext2_open,
    .close    = ext2_close,
    .read     = ext2_read,
    .write    = ext2_write,
    .readat   = ext2_readat,
    .writeat  = ext2_writeat,
    .getdents = ext2_getdents,
    .lseek    = ext2_lseek,
    .truncate = ext2_truncate,
    .stat     = ext2_stat,
    .fstat    = ext2_fstat,
    .mkdir    = ext2_mkdir,
    .unlink   = ext2_unlink,
    .link     = ext2_link,
    .symlink  = ext2_symlink,
    .readlink = ext2_readlink,
    .rename   = ext2_rename,
    .mknod    = ext2_mknod,
    .is_dir   = ext2_is_dir,
    .namei    = ext2_namei,
};
