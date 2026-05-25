#pragma once

#include "fs/vfs/inode.h"
#include "param.h"
#include "lock/lock.h"

#define DIRSIZ 50
#define ROOTINO 1
#define BSIZE 512
#define CONSOLE 1

/*
 * fs_t identifies a filesystem backend family.
 * filesystem_t identifies one mounted filesystem instance.
 */
typedef enum {
    FS_NONE = 0,
    FAT32 = 1,
    EXT4 = 2,
    XV6FS = 3,
    EXT2 = 4,
} fs_t;

#define FS_TYPE_COUNT 5
#define NMOUNT 8  // max number of simultaneous mounts

/*
 * mount_entry — one slot in the mount table.
 * Supports multiple instances of the same filesystem type.
 */
struct mount_entry {
    struct filesystem *fs;
    int active;
};

struct filesystem;
struct file;
struct kstat;
struct statfs;
struct timespec;

/*
 * Generic Linux dirent64 — used by getdents64 across all backends.
 * Not ext4-specific; defined here so the VFS layer and syscall code
 * don't need to include backend headers.
 */
struct linux_dirent64 {
    uint64 d_ino;
    int64  d_off;
    unsigned short d_reclen;
    unsigned char  d_type;
    char d_name[0];
};

/*
 * Per-filesystem operation table.
 *
 * VFS contract:
 *   1. syscall/file code calls only VFS wrappers;
 *   2. VFS normalizes user paths;
 *   3. VFS resolves the owner filesystem by longest mount-prefix match;
 *   4. VFS converts global paths to backend-local paths;
 *   5. concrete backends receive only their local path namespace.
 *
 * A backend may leave unsupported operations NULL. The VFS wrapper must
 * translate that to failure rather than special-casing a filesystem type in
 * syscall code.
 */
struct filesystem_op {
    int (*mount)(struct filesystem *fs, unsigned long rwflag, void *data);
    int (*umount)(struct filesystem *fs);
    int (*statfs)(struct filesystem *fs, struct statfs *buf);
    int (*flush)(struct filesystem *fs);

    int (*open)(struct filesystem *fs, struct file *f);
    void (*close)(struct filesystem *fs, struct file *f);
    int (*read)(struct filesystem *fs, struct file *f, int user_dst, uint64 dst, int n);
    int (*write)(struct filesystem *fs, struct file *f, int user_src, uint64 src, int n);
    int (*readat)(struct filesystem *fs, struct file *f, int user_dst, uint64 dst, int n,
                  uint64 off);
    int (*writeat)(struct filesystem *fs, struct file *f, int user_src, uint64 src, int n,
                   uint64 off);
    int (*getdents)(struct filesystem *fs, struct file *f, struct linux_dirent64 *dirp,
                    int count);
    int64 (*lseek)(struct filesystem *fs, struct file *f, int64 offset, int whence);
    int (*truncate)(struct filesystem *fs, struct file *f, uint64 len);

    int (*stat)(struct filesystem *fs, const char *path, struct kstat *st);
    int (*fstat)(struct filesystem *fs, struct file *f, struct kstat *st);
    int (*mkdir)(struct filesystem *fs, const char *path, uint32 mode);
    int (*unlink)(struct filesystem *fs, const char *path);
    int (*link)(struct filesystem *fs, const char *oldpath, const char *newpath);
    int (*symlink)(struct filesystem *fs, const char *target, const char *path);
    int (*readlink)(struct filesystem *fs, const char *path, uint64 ubuf, size_t bufsize);
    int (*rename)(struct filesystem *fs, const char *oldpath, const char *newpath);
    int (*chmod)(struct filesystem *fs, const char *path, int mode);
    int (*chown)(struct filesystem *fs, const char *path, int owner, int group);
    int (*utimens)(struct filesystem *fs, const char *path, const struct timespec *ts);
    int (*mknod)(struct filesystem *fs, const char *path, uint32 mode, uint32 dev);
    int (*is_dir)(struct filesystem *fs, const char *path);

    struct inode *(*namei)(struct filesystem *fs, const char *path);
};

typedef struct filesystem_op filesystem_op_t;

/*
 * One mounted filesystem instance.
 *
 * mount_point is the VFS-visible absolute path. Backend operations receive
 * paths relative to mount_point via vfs_path_to_fs().
 */
struct filesystem {
    int dev;
    fs_t type;
    struct filesystem_op *fs_op;
    char *mount_point;
    int mount_point_len;
    unsigned long mount_flags;
    void *fs_data;
    void *fs_dev;   // backend-private device handle (blockdev etc.)
    /*
     * Reference count for mount lifetime:
     *   - mount table holds one reference while the filesystem is mounted;
     *   - vfs_lookup_fs()/get_fs_by_*() return one temporary reference;
     *   - cwd, open files, and inodes hold long-lived references.
     *
     * Callers that receive a filesystem_t * from lookup must call
     * vfs_put_fs(). umount succeeds only when no long-lived references exist.
     */
    int ref;
};

typedef struct filesystem filesystem_t;

extern struct mount_entry mount_table[NMOUNT];
extern filesystem_op_t *fs_ops_table[FS_TYPE_COUNT];
extern struct spinlock mount_table_lock;

void filesystem_init(void);
void init_fs_table(void);

int fs_mount(filesystem_t *fs);
int fs_umount(filesystem_t *fs);

filesystem_t *get_fs_by_type(fs_t type);
filesystem_t *get_fs_by_mount_point(const char *mp);

/*
 * Longest-prefix mount lookup. Prefix matching is component-aware:
 * /mnt/fat matches /mnt/fat/a but does not match /mnt/fat2.
 */
filesystem_t *vfs_lookup_fs(const char *path);
void vfs_put_fs(filesystem_t *fs);
void vfs_hold_fs(filesystem_t *fs);
int vfs_path_has_prefix(const char *path, const char *prefix);

/*
 * Convert a VFS-visible absolute path into a backend-local path.
 * If fs is mounted at /mnt/fat, /mnt/fat/a becomes /a.
 * If fs is mounted at /, the path is unchanged.
 */
const char *vfs_path_to_fs(filesystem_t *fs, const char *path, char *buf);
