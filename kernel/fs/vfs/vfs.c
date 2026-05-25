/*
 * vfs.c — VFS dispatch layer.
 *
 * Every function here follows the same pattern:
 *   1. For path-based ops: normalise the path, find the owning
 *      filesystem via vfs_lookup_fs(), then call fs->fs_op->xxx().
 *   2. For fd-based ops: dispatch on f->f_type (pipe / device /
 *      regular) and, for regular files, delegate to
 *      f->vnode.fs->fs_op->xxx().
 */

#include "types.h"
#include "platform.h"
#include "param.h"
#include "defs.h"
#include "lock/lock.h"
#include "fs/stat.h"
#include "fs/fcntl.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/file.h"
#include "fs/vfs/ops.h"
#include "fs/vfs/vfs.h"
#include "errno.h"
#include "ioctl.h"
#include "pipe.h"
#include "proc/proc.h"

/* ================================================================
 *  Path helpers
 * ================================================================ */

void vfs_abspath(const char *path, const char *cwd, char *out)
{
    get_absolute_path(path, cwd, out);
}

void vfs_vnode_path(struct file *f, char *out)
{
    if (!f || !out) return;
    if (!f->vnode.fs || !f->vnode.fs->mount_point ||
        strcmp(f->vnode.fs->mount_point, "/") == 0) {
        strncpy(out, f->vnode.path, MAXPATH - 1);
        out[MAXPATH - 1] = '\0';
        return;
    }

    strncpy(out, f->vnode.fs->mount_point, MAXPATH - 1);
    if (strcmp(f->vnode.path, "/") != 0) {
        int mlen = strlen(out);
        strncpy(out + mlen, f->vnode.path, MAXPATH - 1 - mlen);
    }
    out[MAXPATH - 1] = '\0';
}

/* ================================================================
 *  vfs_open — open a file by path
 *
 *  1. resolve absolute path from cwd
 *  2. find the owning filesystem
 *  3. alloc a struct file, fill vnode
 *  4. call fs_op->open
 *  5. set readable/writable from flags
 * ================================================================ */

int vfs_open(const char *path, int flags, int mode, struct file **out)
{
    char absolute_path[MAXPATH] = {0};
    char fs_path[MAXPATH] = {0};
    struct proc *p = myproc();

    /* special files that don't go through any filesystem */
    if (!strcmp(path, "console") || !strcmp(path, "/dev/console")) {
        struct file *f = filealloc();
        if (!f) return -ENFILE;
        f->f_type   = FD_DEVICE;
        f->f_pos    = 0;
        f->f_major  = CONSOLE;
        f->f_flags  = flags;
        f->readable = file_readable(f);
        f->writable = file_writable(f);
        strcpy(f->vnode.path, "/console");
        *out = f;
        return 0;
    }

    if (!strcmp(path, "/proc/interrupts")) {
        struct file *f = filealloc();
        if (!f) return -ENFILE;
        f->f_type   = FD_INTERRUPT;
        f->f_pos    = 0;
        f->f_flags  = flags;
        f->readable = file_readable(f);
        f->writable = file_writable(f);
        strcpy(f->vnode.path, path);
        *out = f;
        return 0;
    }

    /* dummy files for compatibility */
    if (!strcmp(path, "/etc/localtime") || !strcmp(path, "/etc/adjtime") ||
        !strcmp(path, "/proc/mounts") || !strcmp(path, "/proc/meminfo") ||
        !strcmp(path, "/dev/rtc") || !strcmp(path, "/dev/rtc0") ||
        !strcmp(path, "/dev/misc/rtc")) {
        struct file *f = filealloc();
        if (!f) return -ENFILE;
        f->f_type   = FD_NULL;
        f->f_pos    = 0;
        f->f_flags  = flags;
        f->readable = 1;
        f->writable = 0;
        strcpy(f->vnode.path, path);
        *out = f;
        return 0;
    }

    if (!strcmp(path, "/dev/null")) {
        struct file *f = filealloc();
        if (!f) return -ENFILE;
        f->f_type   = FD_NULL;
        f->f_pos    = 0;
        f->f_flags  = flags;
        f->readable = 1;
        f->writable = 1;
        strcpy(f->vnode.path, path);
        *out = f;
        return 0;
    }

    if (!strcmp(path, "/dev/zero")) {
        struct file *f = filealloc();
        if (!f) return -ENFILE;
        f->f_type   = FD_ZERO;
        f->f_pos    = 0;
        f->f_flags  = flags;
        f->readable = 1;
        f->writable = 1;
        strcpy(f->vnode.path, path);
        *out = f;
        return 0;
    }

    /* resolve against cwd */
    get_absolute_path(path, p->cwd.path, absolute_path);

    /* which filesystem owns this path? */
    filesystem_t *fs = vfs_lookup_fs(absolute_path);
    if (!fs) {
        return -ENOENT;
    }
    if (!fs->fs_op || !fs->fs_op->open) {
        vfs_put_fs(fs);
        return -ENOTSUP;
    }

    /* allocate file and fill vnode */
    struct file *f = filealloc();
    if (!f) {
        vfs_put_fs(fs);
        return -ENFILE;
    }

    f->f_type       = FD_REG;
    f->f_flags      = flags;
    f->f_count      = 1;
    f->vnode.fs     = fs;
    f->readable     = file_readable(f);
    f->writable     = file_writable(f);
    strcpy(f->vnode.path, vfs_path_to_fs(fs, absolute_path, fs_path));

    int rc = fs->fs_op->open(fs, f);
    if (rc < 0) {
        f->f_count = 0;   // mark free
        f->vnode.fs = NULL;
        vfs_put_fs(fs);
        *out = NULL;
        return rc;
    }

    *out = f;
    return 0;
}

/* ================================================================
 *  fd-based read / write — dispatch on f_type
 * ================================================================ */

int vfs_fd_read(struct file *f, uint64 addr, int n)
{
    if (!f || !f->readable)
        return -EBADF;

    if (f->f_type == FD_PIPE)
        return piperead(f->f_pipe, addr, n);

    if (f->f_type == FD_DEVICE) {
        if (f->f_major < 0 || f->f_major >= NDEV || !devsw[f->f_major].read)
            return -ENODEV;
        return devsw[f->f_major].read(1, addr, n);
    }

    if (f->f_type == FD_INTERRUPT)
        return read_interrupt(f, addr, n);

    if (f->f_type == FD_REG) {
        filesystem_t *fs = f->vnode.fs;
        if (!fs || !fs->fs_op || !fs->fs_op->read)
            return -ENOTSUP;
        return fs->fs_op->read(fs, f, 1, addr, n);
    }

    if (f->f_type == FD_NULL)
        return 0;  // /dev/null: always EOF
    if (f->f_type == FD_ZERO) {
        // /dev/zero: fill user buffer with zeros
        if (n <= 0) return 0;
        char *zbuf = kmalloc(n);
        if (!zbuf) return -ENOMEM;
        memset(zbuf, 0, n);
        if (copyout(myproc()->pagetable, addr, zbuf, n) < 0) {
            kfree(zbuf);
            return -EFAULT;
        }
        kfree(zbuf);
        return n;
    }

    return -EBADF;
}

int vfs_fd_write(struct file *f, uint64 addr, int n)
{
    if (!f || !f->writable)
        return -EBADF;

    if (f->f_type == FD_PIPE)
        return pipewrite(f->f_pipe, addr, n);

    if (f->f_type == FD_DEVICE) {
        if (f->f_major < 0 || f->f_major >= NDEV || !devsw[f->f_major].write)
            return -ENODEV;
        return devsw[f->f_major].write(1, addr, n);
    }

    if (f->f_type == FD_REG) {
        filesystem_t *fs = f->vnode.fs;
        if (!fs || !fs->fs_op || !fs->fs_op->write)
            return -ENOTSUP;
        return fs->fs_op->write(fs, f, 1, addr, n);
    }

    if (f->f_type == FD_ZERO || f->f_type == FD_NULL)
        return n;  // /dev/zero, /dev/null: discard writes

    return -EBADF;
}

int vfs_fd_readat(struct file *f, uint64 addr, int n, uint64 off)
{
    if (!f || !f->readable)
        return -EBADF;

    if (f->f_type == FD_REG) {
        filesystem_t *fs = f->vnode.fs;
        if (!fs || !fs->fs_op || !fs->fs_op->readat)
            return -ENOTSUP;
        return fs->fs_op->readat(fs, f, 1, addr, n, off);
    }

    return -ESPIPE;
}

int vfs_fd_writeat(struct file *f, uint64 addr, int n, uint64 off)
{
    if (!f || !f->writable)
        return -EBADF;

    if (f->f_type == FD_REG) {
        filesystem_t *fs = f->vnode.fs;
        if (!fs || !fs->fs_op || !fs->fs_op->writeat)
            return -ENOTSUP;
        return fs->fs_op->writeat(fs, f, 1, addr, n, off);
    }

    return -ESPIPE;
}

int vfs_kreadat(struct file *f, uint64 addr, int n, uint64 off)
{
    if (!f || !f->readable || f->f_type != FD_REG)
        return -EBADF;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->readat)
        return -ENOTSUP;
    return fs->fs_op->readat(fs, f, 0, addr, n, off);
}

int vfs_kwriteat(struct file *f, uint64 addr, int n, uint64 off)
{
    if (!f || !f->writable || f->f_type != FD_REG)
        return -EBADF;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->writeat)
        return -ENOTSUP;
    return fs->fs_op->writeat(fs, f, 0, addr, n, off);
}

int vfs_kread(struct file *f, uint64 addr, int n)
{
    if (!f || !f->readable || f->f_type != FD_REG)
        return -EBADF;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->read)
        return -ENOTSUP;
    return fs->fs_op->read(fs, f, 0, addr, n);
}

int vfs_kwrite(struct file *f, uint64 addr, int n)
{
    if (!f || !f->writable || f->f_type != FD_REG)
        return -EBADF;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->write)
        return -ENOTSUP;
    return fs->fs_op->write(fs, f, 0, addr, n);
}

int vfs_kfstat(struct file *f, struct kstat *st)
{
    if (!f || !st)
        return -EINVAL;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->fstat)
        return -ENOTSUP;
    return fs->fs_op->fstat(fs, f, st);
}

/* ================================================================
 *  fd-based stat / statx / getdents / lseek / truncate / close
 * ================================================================ */

int vfs_fd_fstat(struct file *f, uint64 user_addr)
{
    struct proc *p = myproc();
    struct kstat st;

    if (!f)
        return -EBADF;

    /* synthetic stat for special fds */
    if (f->vnode.fs == NULL || f->vnode.data == NULL) {
        memset(&st, 0, sizeof(st));
        st.st_dev     = 0;
        st.st_ino     = 1;
        st.st_mode    = 0x81A4;
        st.st_nlink   = 1;
        st.st_size    = 0;
        st.st_blksize = 4096;
        st.st_blocks  = 1;
        if (copyout(p->pagetable, user_addr, (char *)&st, sizeof(st)) < 0)
            return -EFAULT;
        return 0;
    }

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->fstat)
        return -ENOTSUP;

    memset(&st, 0, sizeof(st));
    int ret = fs->fs_op->fstat(fs, f, &st);
    if (ret < 0)
        return ret;

    if (copyout(p->pagetable, user_addr, (char *)&st, sizeof(st)) < 0)
        return -EFAULT;
    return 0;
}

int vfs_fd_statx(struct file *f, uint64 user_addr)
{
    struct proc *p = myproc();
    struct kstat ks;
    struct statx sx;

    if (!f)
        return -EBADF;

    if (f->vnode.fs == NULL || f->vnode.data == NULL) {
        memset(&sx, 0, sizeof(sx));
        sx.stx_blksize = 4096;
        sx.stx_nlink   = 1;
        sx.stx_mode    = 0x81A4;
        sx.stx_ino     = 1;
        sx.stx_size    = 0;
        sx.stx_blocks  = 1;
        if (copyout(p->pagetable, user_addr, (char *)&sx, sizeof(sx)) < 0)
            return -EFAULT;
        return 0;
    }

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->fstat)
        return -ENOTSUP;

    int ret = fs->fs_op->fstat(fs, f, &ks);
    if (ret < 0)
        return ret;

    memset(&sx, 0, sizeof(sx));
    sx.stx_blksize = ks.st_blksize;
    sx.stx_nlink   = ks.st_nlink;
    sx.stx_uid     = ks.st_uid;
    sx.stx_gid     = ks.st_gid;
    sx.stx_mode    = (uint16)ks.st_mode;
    sx.stx_ino     = ks.st_ino;
    sx.stx_size    = ks.st_size;
    sx.stx_blocks  = ks.st_blocks;
    sx.stx_atime.tv_sec  = ks.st_atime_sec;
    sx.stx_atime.tv_nsec = (uint32)ks.st_atime_nsec;
    sx.stx_ctime.tv_sec  = ks.st_ctime_sec;
    sx.stx_ctime.tv_nsec = (uint32)ks.st_ctime_nsec;
    sx.stx_mtime.tv_sec  = ks.st_mtime_sec;
    sx.stx_mtime.tv_nsec = (uint32)ks.st_mtime_nsec;

    if (copyout(p->pagetable, user_addr, (char *)&sx, sizeof(sx)) < 0)
        return -EFAULT;
    return 0;
}

int vfs_fd_getdents(struct file *f, struct linux_dirent64 *dirp, int count)
{
    if (!f || f->f_type != FD_REG)
        return -EBADF;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->getdents)
        return -ENOTSUP;

    return fs->fs_op->getdents(fs, f, dirp, count);
}

int64 vfs_fd_lseek(struct file *f, int64 offset, int whence)
{
    if (!f || f->f_type != FD_REG)
        return -EBADF;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->lseek)
        return -ESPIPE;

    return fs->fs_op->lseek(fs, f, offset, whence);
}

int vfs_fd_truncate(struct file *f, uint64 len)
{
    if (!f || f->f_type != FD_REG)
        return -EBADF;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->truncate)
        return -ENOTSUP;

    return fs->fs_op->truncate(fs, f, len);
}

int vfs_fd_chown(struct file *f, int owner, int group)
{
    if (!f || f->f_type != FD_REG)
        return -EBADF;

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->chown)
        return -ENOTSUP;

    return fs->fs_op->chown(fs, f->vnode.path, owner, group);
}

void vfs_fd_close(struct file *f)
{
    if (!f)
        return;

    if (f->f_type == FD_PIPE) {
        pipeclose(f->f_pipe, f->writable);
        return;
    }

    if (f->f_type == FD_REG || f->f_type == FD_DEVICE) {
        filesystem_t *fs = f->vnode.fs;
        if (fs && fs->fs_op && fs->fs_op->close)
            fs->fs_op->close(fs, f);
        if (f->removed && fs && fs->fs_op && fs->fs_op->unlink)
            fs->fs_op->unlink(fs, f->vnode.path);
        if (fs)
            vfs_put_fs(fs);
    }
}

/* ================================================================
 *  Path-based operations
 * ================================================================ */

int vfs_stat(const char *path, struct kstat *st)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->stat) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->stat(fs, vfs_path_to_fs(fs, abs, fs_path), st);
    vfs_put_fs(fs);
    return ret;
}

int vfs_mkdir(const char *path, uint32 mode)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->mkdir) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->mkdir(fs, vfs_path_to_fs(fs, abs, fs_path), mode);
    vfs_put_fs(fs);
    return ret;
}

int vfs_unlink(const char *path)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->unlink) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->unlink(fs, vfs_path_to_fs(fs, abs, fs_path));
    vfs_put_fs(fs);
    return ret;
}

int vfs_link(const char *oldpath, const char *newpath)
{
    char old_abs[MAXPATH], new_abs[MAXPATH];
    char old_fs_path[MAXPATH], new_fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(oldpath, pr->cwd.path, old_abs);
    get_absolute_path(newpath, pr->cwd.path, new_abs);

    filesystem_t *fs = vfs_lookup_fs(old_abs);
    filesystem_t *new_fs = vfs_lookup_fs(new_abs);
    if (!fs || !new_fs) {
        vfs_put_fs(fs);
        vfs_put_fs(new_fs);
        return -ENOENT;
    }
    if (fs != new_fs) {
        vfs_put_fs(fs);
        vfs_put_fs(new_fs);
        return -EXDEV;
    }
    if (!fs->fs_op || !fs->fs_op->link) {
        vfs_put_fs(fs);
        vfs_put_fs(new_fs);
        return -ENOTSUP;
    }
    int ret = fs->fs_op->link(fs, vfs_path_to_fs(fs, old_abs, old_fs_path),
                              vfs_path_to_fs(fs, new_abs, new_fs_path));
    vfs_put_fs(fs);
    vfs_put_fs(new_fs);
    return ret;
}

int vfs_symlink(const char *target, const char *linkpath)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(linkpath, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->symlink) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->symlink(fs, target, vfs_path_to_fs(fs, abs, fs_path));
    vfs_put_fs(fs);
    return ret;
}

int vfs_readlink(const char *path, uint64 ubuf, size_t bufsize)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->readlink) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->readlink(fs, vfs_path_to_fs(fs, abs, fs_path), ubuf, bufsize);
    vfs_put_fs(fs);
    return ret;
}

int vfs_rename(const char *oldpath, const char *newpath)
{
    char old_abs[MAXPATH], new_abs[MAXPATH];
    char old_fs_path[MAXPATH], new_fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(oldpath, pr->cwd.path, old_abs);
    get_absolute_path(newpath, pr->cwd.path, new_abs);

    filesystem_t *fs = vfs_lookup_fs(old_abs);
    filesystem_t *new_fs = vfs_lookup_fs(new_abs);
    if (!fs || !new_fs) {
        vfs_put_fs(fs);
        vfs_put_fs(new_fs);
        return -ENOENT;
    }
    if (fs != new_fs) {
        vfs_put_fs(fs);
        vfs_put_fs(new_fs);
        return -EXDEV;
    }
    if (!fs->fs_op || !fs->fs_op->rename) {
        vfs_put_fs(fs);
        vfs_put_fs(new_fs);
        return -ENOTSUP;
    }
    int ret = fs->fs_op->rename(fs, vfs_path_to_fs(fs, old_abs, old_fs_path),
                                vfs_path_to_fs(fs, new_abs, new_fs_path));
    vfs_put_fs(fs);
    vfs_put_fs(new_fs);
    return ret;
}

int vfs_chmod(const char *path, int mode)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->chmod) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->chmod(fs, vfs_path_to_fs(fs, abs, fs_path), mode);
    vfs_put_fs(fs);
    return ret;
}

int vfs_chown(const char *path, int owner, int group)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->chown) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->chown(fs, vfs_path_to_fs(fs, abs, fs_path), owner, group);
    vfs_put_fs(fs);
    return ret;
}

int vfs_utimens(const char *path, const struct timespec *ts)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->utimens) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->utimens(fs, vfs_path_to_fs(fs, abs, fs_path), ts);
    vfs_put_fs(fs);
    return ret;
}

int vfs_mknod(const char *path, uint32 mode, uint32 dev)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->mknod) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->mknod(fs, vfs_path_to_fs(fs, abs, fs_path), mode, dev);
    vfs_put_fs(fs);
    return ret;
}

int vfs_is_dir(const char *path)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs) return -ENOENT;
    if (!fs->fs_op || !fs->fs_op->is_dir) { vfs_put_fs(fs); return -ENOTSUP; }
    int ret = fs->fs_op->is_dir(fs, vfs_path_to_fs(fs, abs, fs_path));
    vfs_put_fs(fs);
    return ret;
}

struct inode *vfs_namei(const char *path)
{
    char abs[MAXPATH], fs_path[MAXPATH];
    struct proc *pr = myproc();
    get_absolute_path(path, pr->cwd.path, abs);
    filesystem_t *fs = vfs_lookup_fs(abs);
    if (!fs || !fs->fs_op || !fs->fs_op->namei) { vfs_put_fs(fs); return NULL; }
    struct inode *ip = fs->fs_op->namei(fs, vfs_path_to_fs(fs, abs, fs_path));
    if (ip) {
        ip->i_fs = fs;
        vfs_hold_fs(fs);
    }
    vfs_put_fs(fs);
    return ip;
}

/* ================================================================
 *  Filesystem-level
 * ================================================================ */

int vfs_flush(struct filesystem *fs)
{
    if (!fs)
        return -EINVAL;
    if (!fs->fs_op || !fs->fs_op->flush)
        return -ENOTSUP;
    return fs->fs_op->flush(fs);
}
