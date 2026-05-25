#include "types.h"
#include "hal/arch.h"
#include "defs.h"
#include "param.h"
#include "fs/stat.h"
#include "fs/fcntl.h"
#include "time.h"
#include "proc/proc.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/file.h"
#include "fs/vfs/vfs.h"

/* ============================================================================
 *  Path-based VFS operations
 *
 *  Each function:
 *    1. Resolves the owning filesystem via vfs_lookup_fs()
 *    2. Converts the global path to a backend-local path via vfs_path_to_fs()
 *    3. Dispatches to the concrete filesystem_op callback
 * ============================================================================ */

int vfs_open(const char *path, int flags, int omode, struct file **f) {
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->open)
        return -1;

    struct file *file = filealloc();
    if (!file)
        return -1;

    char localbuf[MAXPATH];
    const char *local = vfs_path_to_fs(fs, path, localbuf);

    file->f_type  = FD_REG;
    file->f_flags = flags;
    file->f_pos   = 0;
    strcpy(file->vnode.path, local);
    file->vnode.fs = fs;

    int ret = fs->fs_op->open(fs, file);
    if (ret < 0) {
        fileclose(file);
        return ret;
    }

    *f = file;
    return 0;
}

int vfs_stat(const char *path, struct kstat *st) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->stat)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->stat(fs, local, st);
}

int vfs_mkdir(const char *path, uint32 mode) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->mkdir)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->mkdir(fs, local, mode);
}

int vfs_mknod(const char *path, uint32 mode, uint32 dev) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->mknod)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->mknod(fs, local, mode, dev);
}

int vfs_unlink(const char *path) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->unlink)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->unlink(fs, local);
}

int vfs_link(const char *oldpath, const char *newpath) {
    char oldbuf[MAXPATH], newbuf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(oldpath);
    if (!fs || !fs->fs_op || !fs->fs_op->link)
        return -1;
    const char *local_old = vfs_path_to_fs(fs, oldpath, oldbuf);
    const char *local_new = vfs_path_to_fs(fs, newpath, newbuf);
    return fs->fs_op->link(fs, local_old, local_new);
}

int vfs_rename(const char *oldpath, const char *newpath) {
    char oldbuf[MAXPATH], newbuf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(oldpath);
    if (!fs || !fs->fs_op || !fs->fs_op->rename)
        return -1;
    const char *local_old = vfs_path_to_fs(fs, oldpath, oldbuf);
    const char *local_new = vfs_path_to_fs(fs, newpath, newbuf);
    return fs->fs_op->rename(fs, local_old, local_new);
}

int vfs_symlink(const char *target, const char *linkpath) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(linkpath);
    if (!fs || !fs->fs_op || !fs->fs_op->symlink)
        return -1;
    const char *local = vfs_path_to_fs(fs, linkpath, buf);
    return fs->fs_op->symlink(fs, target, local);
}

int vfs_readlink(const char *path, uint64 ubuf, size_t bufsize) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->readlink)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->readlink(fs, local, ubuf, bufsize);
}

int vfs_chmod(const char *path, int mode) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->chmod)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->chmod(fs, local, mode);
}

int vfs_chown(const char *path, int owner, int group) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->chown)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->chown(fs, local, owner, group);
}

int vfs_utimens(const char *path, const struct timespec *ts) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->utimens)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->utimens(fs, local, ts);
}

int vfs_is_dir(const char *path) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->is_dir)
        return -1;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->is_dir(fs, local);
}

struct inode *vfs_namei(const char *path) {
    char buf[MAXPATH];
    filesystem_t *fs = vfs_lookup_fs(path);
    if (!fs || !fs->fs_op || !fs->fs_op->namei)
        return NULL;
    const char *local = vfs_path_to_fs(fs, path, buf);
    return fs->fs_op->namei(fs, local);
}

/* ============================================================================
 *  File-descriptor-based VFS operations
 *
 *  These operate on an already-open struct file. The owning filesystem is
 *  obtained from f->vnode.fs and dispatch goes through the filesystem_op table.
 * ============================================================================ */

int vfs_fd_lseek(struct file *f, int offset, int whence) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->lseek)
        return -1;
    return fs->fs_op->lseek(fs, f, offset, whence);
}

int vfs_fd_getdents(struct file *f, struct linux_dirent64 *dirp, int count) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->getdents)
        return -1;
    return fs->fs_op->getdents(fs, f, dirp, count);
}

int vfs_fd_read(struct file *f, uint64 addr, int n) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->read)
        return -1;
    return fs->fs_op->read(fs, f, 1, addr, n);
}

int vfs_fd_write(struct file *f, uint64 addr, int n) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->write)
        return -1;
    return fs->fs_op->write(fs, f, 1, addr, n);
}

int vfs_fd_readat(struct file *f, uint64 addr, int n, uint64 offset) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->readat)
        return -1;
    return fs->fs_op->readat(fs, f, 1, addr, n, offset);
}

int vfs_fd_writeat(struct file *f, uint64 addr, int n, uint64 offset) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->writeat)
        return -1;
    return fs->fs_op->writeat(fs, f, 1, addr, n, offset);
}

int vfs_fd_truncate(struct file *f, uint64 length) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->truncate)
        return -1;
    return fs->fs_op->truncate(fs, f, length);
}

int vfs_fd_chown(struct file *f, int owner, int group) {
    char buf[MAXPATH];
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->chown)
        return -1;
    const char *local = vfs_path_to_fs(fs, f->vnode.path, buf);
    return fs->fs_op->chown(fs, local, owner, group);
}

void vfs_fd_close(struct file *f) {
    filesystem_t *fs = f->vnode.fs;
    if (fs && fs->fs_op && fs->fs_op->close)
        fs->fs_op->close(fs, f);
}

int vfs_fd_fstat(struct file *f, uint64 addr) {
    filesystem_t *fs = f->vnode.fs;
    struct kstat st;
    if (!fs || !fs->fs_op || !fs->fs_op->fstat)
        return -1;
    int ret = fs->fs_op->fstat(fs, f, &st);
    if (ret < 0) return ret;
    struct proc *p = myproc();
    if (copyout(p->pagetable, addr, (char *)&st, sizeof(st)) < 0)
        return -1;
    return 0;
}

int vfs_fd_statx(struct file *f, uint64 addr) {
    filesystem_t *fs = f->vnode.fs;
    struct statx sx;
    struct kstat ks;
    if (!fs || !fs->fs_op || !fs->fs_op->fstat)
        return -1;
    int ret = fs->fs_op->fstat(fs, f, &ks);
    if (ret < 0) return ret;
    memset(&sx, 0, sizeof(sx));
    sx.stx_mask = 0x7ffU;
    sx.stx_mode = ks.st_mode;
    sx.stx_size = ks.st_size;
    sx.stx_ino  = ks.st_ino;
    sx.stx_nlink = ks.st_nlink;
    sx.stx_blksize = ks.st_blksize;
    sx.stx_blocks  = ks.st_blocks;
    sx.stx_dev_major = 0;
    sx.stx_dev_minor = 0;
    struct proc *p = myproc();
    if (copyout(p->pagetable, addr, (char *)&sx, sizeof(sx)) < 0)
        return -1;
    return 0;
}

/* ============================================================================
 *  Kernel-side I/O operations
 *
 *  These read/write using kernel virtual addresses (no copyin/copyout).
 *  The user_dst / user_src flags are set to 0 to indicate kernel buffers.
 * ============================================================================ */

int vfs_kread(struct file *f, uint64 addr, int n) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->read)
        return -1;
    return fs->fs_op->read(fs, f, 0, addr, n);
}

int vfs_kreadat(struct file *f, uint64 addr, int n, uint64 offset) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->readat)
        return -1;
    return fs->fs_op->readat(fs, f, 0, addr, n, offset);
}

int vfs_kwrite(struct file *f, uint64 addr, int n) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->write)
        return -1;
    return fs->fs_op->write(fs, f, 0, addr, n);
}

int vfs_kwriteat(struct file *f, uint64 addr, int n, uint64 offset) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->writeat)
        return -1;
    return fs->fs_op->writeat(fs, f, 0, addr, n, offset);
}

int vfs_kfstat(struct file *f, struct kstat *st) {
    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->fstat)
        return -1;
    return fs->fs_op->fstat(fs, f, st);
}

/* ============================================================================
 *  Filesystem-level utility operations
 * ============================================================================ */

int vfs_flush(struct filesystem *fs) {
    if (!fs || !fs->fs_op || !fs->fs_op->flush)
        return -1;
    return fs->fs_op->flush(fs);
}

void vfs_vnode_path(struct file *f, char *buf) {
    if (f && buf)
        strcpy(buf, f->vnode.path);
}
