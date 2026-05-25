#pragma once

#include "types.h"
#include "hal/arch.h"
#include "param.h"
#include "lock/lock.h"

struct file;
struct filesystem;

/*
 * vnode — per-open-file VFS handle.
 * Holds a pointer back to the owning filesystem, the path within
 * that filesystem, and an opaque data pointer for fs-private state
 * (e.g. ext4_file*, ext4_dir*, FATFS_FILE*, …).
 */
struct vnode {
    struct filesystem *fs;   // owning filesystem
    char  path[MAXPATH];     // path within this filesystem
    void *data;              // fs-private handle
    uint32 type;             // fs-private type tag (e.g. DT_REG / DT_DIR)
};

struct file {
    enum {
        FD_NONE,
        FD_PIPE,
        FD_REG,
        FD_DEVICE,
        FD_ZERO = 8,
        FD_NULL = 9,
    } f_type;
    int    f_flags;
    uint64 f_pos;
    uint16 f_count;
    short  f_major;

    char readable;
    char writable;

    struct pipe   *f_pipe;   // FD_PIPE
    struct inode  *f_ip;     // FD_REG / FD_DEVICE
    struct vnode   vnode;    // VFS vnode (per-fs data)

    uint32 removed;          // unlinkat marker: delete on last close
};

#define FD_INTERRUPT 18

struct devsw {
    int (*read)(int, uint64, int);
    int (*write)(int, uint64, int);
};

extern struct devsw devsw[];

struct iovec {
    void *iov_base;
    int   iov_len;
};

#define IOV_MAX 1024

/* file table */
void           fileinit(void);
struct file   *filealloc(void);
struct file   *filedup(struct file *f);
void           fileclose(struct file *f);

int  file_readable(struct file *f);
int  file_writable(struct file *f);

// file operations (defined in kernel/fs/vfs/file.c)
struct file_operations {
    struct file *(*dup)(struct file *self);
    void (*close)(struct file *self);
    int (*read)(struct file *self, uint64 addr, int n);
    int (*readat)(struct file *self, uint64 addr, int n, uint64 offset);
    int (*write)(struct file *self, uint64 addr, int n);
    int (*writeat)(struct file *self, uint64 addr, int n, uint64 offset);
    int (*writable)(struct file *self);
    int (*readable)(struct file *self);
    int (*fstat)(struct file *self, uint64 addr);
    int (*statx)(struct file *self, uint64 addr);
};
struct file_operations *get_fops(void);
