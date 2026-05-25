#pragma once

#include "types.h"

/* Forward declarations for types defined in other VFS / FS headers.
 * Including the full headers here would create circular dependencies,
 * so we forward-declare everything and let the .c files pull in the
 * concrete definitions.
 */
struct file;
struct filesystem;
struct inode;
struct kstat;
struct timespec;
struct linux_dirent64;

/*
 * ============================================================================
 *  Path-based VFS operations
 *
 *  Each of these wraps a filesystem_op call.  The VFS layer resolves the
 *  owning filesystem by longest mount-prefix match, converts the global
 *  path to a backend-local path, and dispatches to the concrete backend.
 * ============================================================================
 */

/** Open or create a file.  On success *f points to the new struct file. */
int vfs_open(const char *path, int flags, int omode, struct file **f);

/** Retrieve metadata for a path (stat). */
int vfs_stat(const char *path, struct kstat *st);

/** Create a directory. */
int vfs_mkdir(const char *path, uint32 mode);

/** Create a device node (mknod). */
int vfs_mknod(const char *path, uint32 mode, uint32 dev);

/** Remove a directory entry (unlink). */
int vfs_unlink(const char *path);

/** Create a hard link. */
int vfs_link(const char *oldpath, const char *newpath);

/** Rename a file or directory. */
int vfs_rename(const char *oldpath, const char *newpath);

/** Create a symbolic link. */
int vfs_symlink(const char *target, const char *linkpath);

/** Read the target of a symbolic link. */
int vfs_readlink(const char *path, uint64 ubuf, size_t bufsize);

/** Change file mode (permissions). */
int vfs_chmod(const char *path, int mode);

/** Change file owner and group. */
int vfs_chown(const char *path, int owner, int group);

/** Set file access and modification times (utimens). */
int vfs_utimens(const char *path, const struct timespec *ts);

/** Test whether a path refers to a directory. */
int vfs_is_dir(const char *path);

/** Look up an inode by path name (namei). */
struct inode *vfs_namei(const char *path);

/*
 * ============================================================================
 *  File-descriptor-based VFS operations
 *
 *  These operate on an already-open struct file, dispatching through the
 *  owning filesystem's operation table.
 * ============================================================================
 */

/** Reposition read/write file offset (lseek). */
int vfs_fd_lseek(struct file *f, int offset, int whence);

/** Get directory entries (getdents64). */
int vfs_fd_getdents(struct file *f, struct linux_dirent64 *dirp, int count);

/** Read from file at current offset. */
int vfs_fd_read(struct file *f, uint64 addr, int n);

/** Write to file at current offset. */
int vfs_fd_write(struct file *f, uint64 addr, int n);

/** Read at a specific offset without changing f_pos (pread). */
int vfs_fd_readat(struct file *f, uint64 addr, int n, uint64 offset);

/** Write at a specific offset without changing f_pos (pwrite). */
int vfs_fd_writeat(struct file *f, uint64 addr, int n, uint64 offset);

/** Close an fd-level file handle. */
void vfs_fd_close(struct file *f);

/** fstat via fd. */
int vfs_fd_fstat(struct file *f, uint64 addr);

/** statx via fd. */
int vfs_fd_statx(struct file *f, uint64 addr);

/** Truncate a file to a specified length (ftruncate). */
int vfs_fd_truncate(struct file *f, uint64 length);

/** Change owner and group of an open file (fchown). */
int vfs_fd_chown(struct file *f, int owner, int group);

/*
 * ============================================================================
 *  Kernel-side I/O operations
 *
 *  These read/write using kernel virtual addresses (no copyin/copyout).
 *  Used by sendfile, splice, copy_file_range and similar in-kernel
 *  data transfer paths.
 * ============================================================================
 */

/** Kernel-side read from file at current offset. */
int vfs_kread(struct file *f, uint64 addr, int n);

/** Kernel-side read from file at a specific offset. */
int vfs_kreadat(struct file *f, uint64 addr, int n, uint64 offset);

/** Kernel-side write to file at current offset. */
int vfs_kwrite(struct file *f, uint64 addr, int n);

/** Kernel-side write to file at a specific offset. */
int vfs_kwriteat(struct file *f, uint64 addr, int n, uint64 offset);

/** Kernel-side fstat (no copyout). */
int vfs_kfstat(struct file *f, struct kstat *st);

/*
 * ============================================================================
 *  Filesystem-level utility operations
 * ============================================================================
 */

/** Flush all cached data for a filesystem. */
int vfs_flush(struct filesystem *fs);

/** Copy the vnode path from a struct file into buf (MAXPATH bytes). */
void vfs_vnode_path(struct file *f, char *buf);
