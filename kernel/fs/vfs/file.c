#include "types.h"
#include "hal/arch.h"
#include "param.h"
#include "defs.h"
#include "lock/lock.h"
#include "fs/fcntl.h"
#include "fs/stat.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/file.h"
#include "memlayout.h"

#include "proc/proc.h"

#ifdef LOONGARCH
#include "dev/pci/pci.h"
#endif

struct devsw devsw[NDEV];
struct {
    struct spinlock lock;
    struct file file[NFILE];
} ftable;

/* Allocate a file structure. */
struct file *filealloc(void) {
    struct file *f;

    acquire(&ftable.lock);
    for (f = ftable.file; f < ftable.file + NFILE; f++) {
        if (f->f_count == 0) {
            f->f_count = 1;
            release(&ftable.lock);
            return f;
        }
    }
    release(&ftable.lock);
    return 0;
}

/* Increment ref count for file f. */
struct file *filedup(struct file *f) {
    if (f == NULL) {
        return NULL;
    }
    acquire(&ftable.lock);
    if (f->f_count < 1) panic("filedup");
    f->f_count++;
    release(&ftable.lock);
    return f;
}

/* Close file f.  (Decrement ref count, close when reaches 0.) */
void fileclose(struct file *f) {
    struct file ff;

    acquire(&ftable.lock);
    if (f->f_count < 1) panic("fileclose");
    if (--f->f_count > 0) {
        release(&ftable.lock);
        return;
    }
    ff = *f;
    f->f_count = 0;
    f->f_type = FD_NONE;
    release(&ftable.lock);

    if (ff.f_type == FD_PIPE) {
        pipeclose(ff.f_pipe, file_writable(&ff));
    } else if (ff.f_type == FD_REG || ff.f_type == FD_DEVICE) {
        filesystem_t *fs = ff.vnode.fs;
        if (fs && fs->fs_op && fs->fs_op->close)
            fs->fs_op->close(fs, &ff);
        if (ff.removed && fs && fs->fs_op && fs->fs_op->unlink) {
            fs->fs_op->unlink(fs, ff.vnode.path);
            ff.removed = 0;
        }
    }
}

/* Get metadata about file f. */
/* addr is a user virtual address, pointing to a struct stat. */
int filestat(struct file *f, uint64 addr) {
    struct proc *p = myproc();
    struct kstat st;

    if (f->vnode.data == NULL) {
        memset(&st, 0, sizeof(st));
        st.st_dev     = 0;
        st.st_ino     = 1;
        st.st_mode    = 0x81A4;
        st.st_nlink   = 1;
        st.st_size    = 0;
        st.st_blksize = 4096;
        st.st_blocks  = 1;
        if (copyout(p->pagetable, addr, (char *)(&st), sizeof(st)) < 0) return -1;
        return 0;
    }

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->fstat)
        return -1;
    if (fs->fs_op->fstat(fs, f, &st) < 0)
        return -1;

    if (copyout(p->pagetable, addr, (char *)(&st), sizeof(st)) < 0) return -1;
    return 0;
}

int filestatx(struct file *f, uint64 addr) {
    struct proc *p = myproc();
    struct statx sx;
    struct kstat ks;

    if (f->vnode.data == NULL) {
        memset(&sx, 0, sizeof(sx));
        sx.stx_blksize = 4096;
        sx.stx_nlink   = 1;
        sx.stx_mode    = 0x81A4;
        sx.stx_ino     = 1;
        sx.stx_size    = 0;
        sx.stx_blocks  = 1;
        if (copyout(p->pagetable, addr, (char *)(&sx), sizeof(sx)) < 0) return -1;
        return 0;
    }

    filesystem_t *fs = f->vnode.fs;
    if (!fs || !fs->fs_op || !fs->fs_op->fstat)
        return -1;
    if (fs->fs_op->fstat(fs, f, &ks) < 0)
        return -1;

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
    if (copyout(p->pagetable, addr, (char *)(&sx), sizeof(sx)) < 0) return -1;
    return 0;
}

int read_interrupt(struct file *f, uint64 addr, int n) {
    char buf[1024];
    int len = 0;
    acquire(&interrupt);
    uint64 virtio_counter = get_virtio();
    uint64 clock_counter = get_clock();
    uint64 uart_counter = get_uart();
    release(&interrupt);

#ifdef RISCV
    if (virtio_counter > 0) {
        // printf("get_virtio() = %lu\n", get_virtio());
        len +=
            snprintf(buf + len, sizeof(buf) - len, "%d:        %lu\n", VIRTIO0_IRQ, virtio_counter);
    }
    if (clock_counter > 0) {
        // printf("get_clock() = %lu\n", get_clock());
        len += snprintf(buf + len, sizeof(buf) - len, "%d:        %lu\n", CLOCK_IRQ, clock_counter);
    }
    if (uart_counter > 0) {
        // printf("get_uart() = %lu\n", get_uart());
        len += snprintf(buf + len, sizeof(buf) - len, "%d:        %lu\n", UART0_IRQ, uart_counter);
    }
#elif defined(LOONGARCH)
    if (uart_counter > 0) {
        // printf("get_uart() = %lu\n", get_uart());
        len += snprintf(buf + len, sizeof(buf) - len, "%d:        %lu\n", UART0_IRQ, uart_counter);
    }
    if (clock_counter > 0) {
        // printf("get_clock() = %lu\n", get_clock());
        len += snprintf(buf + len, sizeof(buf) - len, "%d:        %lu\n", CLOCK_IRQ, clock_counter);
    }
    if (virtio_counter > 0) {
        // printf("get_virtio() = %lu\n", get_virtio());
        len += snprintf(buf + len, sizeof(buf) - len, "%d:        %lu\n", PCIE_IRQ, virtio_counter);
    }
#endif

    if (f->f_pos >= len) return 0;  // EOF
    int remain = len - f->f_pos;
    int tocopy = (remain < n) ? remain : n;
    if (copyout(myproc()->pagetable, addr, buf + f->f_pos, tocopy) < 0) return -1;
    f->f_pos += tocopy;
    return tocopy;
}

int fileread(struct file *f, uint64 addr, int n) {
    int r = 0;

#ifdef LA2K1000
    if (f == NULL) {
        printf("[DBG] fileread: NULL file* addr=%lx n=%d\n", addr, n);
        return -1;
    }
#endif

    if (!file_readable(f)) return -1;

    if (f->f_type == FD_INTERRUPT)
        return read_interrupt(f, addr, n);

    if (f->f_type == FD_PIPE) {
        r = piperead(f->f_pipe, addr, n);
    } else if (f->f_type == FD_DEVICE) {
        if (f->f_major < 0 || f->f_major >= NDEV || !devsw[f->f_major].read)
            return -1;
        r = devsw[f->f_major].read(1, addr, n);
    } else if (f->f_type == FD_REG) {
        filesystem_t *fs = f->vnode.fs;
        if (fs && fs->fs_op && fs->fs_op->read)
            r = fs->fs_op->read(fs, f, 1, addr, n);
        else
            r = -1;
    } else if (f->f_type == 9) {
        return 0;  // /dev/null: always EOF
    } else if (f->f_type == 8) {
        // /dev/zero: fill user buffer with zeros
        if (n <= 0) return 0;
        char *zbuf = kmalloc(n);
        if (!zbuf) return -1;
        memset(zbuf, 0, n);
        if (copyout(myproc()->pagetable, addr, zbuf, n) < 0) {
            kfree(zbuf);
            return -1;
        }
        kfree(zbuf);
        return n;
    } else {
        panic("fileread");
    }

    return r;
}

int filewrite(struct file *f, uint64 addr, int n) {
    int ret = 0;

#ifdef LA2K1000
    if (f == NULL) {
        printf("[DBG] filewrite: NULL file* addr=%lx n=%d\n", addr, n);
        return -1;
    }
#endif
    if (!file_writable(f)) return -1;

    if (f->f_type == FD_INTERRUPT) return -1;

    if (f->f_type == FD_PIPE) {
        ret = pipewrite(f->f_pipe, addr, n);
    } else if (f->f_type == FD_DEVICE) {
        if (f->f_major < 0 || f->f_major >= NDEV || !devsw[f->f_major].write)
            return -1;
        ret = devsw[f->f_major].write(1, addr, n);
    } else if (f->f_type == FD_REG) {
        filesystem_t *fs = f->vnode.fs;
        if (fs && fs->fs_op && fs->fs_op->write)
            ret = fs->fs_op->write(fs, f, 1, addr, n);
        else
            ret = -1;
    } else if (f->f_type == 8 || f->f_type == 9) {
        ret = n;  // /dev/zero, /dev/null: discard writes
    } else {
        panic("filewrite");
    }

    return ret;
}

int filewriteat(struct file *f, uint64 addr, int n, uint64 offset) {
    if (!file_writable(f)) return -1;

    if (f->f_type == FD_REG) {
        filesystem_t *fs = f->vnode.fs;
        if (fs && fs->fs_op && fs->fs_op->writeat)
            return fs->fs_op->writeat(fs, f, 0, addr, n, offset);
    }
    return -1;
}

int filereadat(struct file *f, uint64 addr, int n, uint64 offset) {
    if (!file_readable(f)) return -1;

    if (f->f_type == FD_REG) {
        filesystem_t *fs = f->vnode.fs;
        if (fs && fs->fs_op && fs->fs_op->readat)
            return fs->fs_op->readat(fs, f, 0, addr, n, offset);
    }
    return -1;
}

int file_readable(struct file *f) {
    return !(f->f_flags & O_WRONLY);
}

int file_writable(struct file *f) {
    return (f->f_flags & O_WRONLY) || (f->f_flags & O_RDWR);
}

struct file_operations file_ops = {
    .dup      = filedup,
    .close    = fileclose,
    .read     = fileread,
    .readat   = filereadat,
    .write    = filewrite,
    .writeat  = filewriteat,
    .fstat    = filestat,
    .statx    = filestatx,
    .writable = file_writable,
    .readable = file_readable,
};

struct file_operations *get_fops() { return &file_ops; }

void fileinit(void) {
    initlock(&ftable.lock, "ftable");
    memset(ftable.file, 0, sizeof(ftable.file));
}
