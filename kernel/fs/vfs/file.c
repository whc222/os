#include "types.h"
#include "hal/arch.h"
#include "param.h"
#include "defs.h"
#include "lock/lock.h"
#include "fs/fcntl.h"
#include "fs/stat.h"
#include "fs/fcntl.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/file.h"
#include "fs/vfs/vfs.h"
#include "memlayout.h"
#include "pipe.h"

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
            memset(f, 0, sizeof(*f));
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
        vfs_fd_close(&ff);
    }
}

/* Get metadata about file f.  Delegates to VFS layer. */
int filestat(struct file *f, uint64 addr) {
    return vfs_fd_fstat(f, addr);
}

int filestatx(struct file *f, uint64 addr) {
    return vfs_fd_statx(f, addr);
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
        r = vfs_fd_read(f, addr, n);
    } else {
        r = -1;
    }
    return r;
}

int filewrite(struct file *f, uint64 addr, int n) {
    int r = 0;
    if (!file_writable(f)) return -1;
    if (f->f_type == FD_PIPE) {
        r = pipewrite(f->f_pipe, addr, n);
    } else if (f->f_type == FD_DEVICE) {
        if (f->f_major < 0 || f->f_major >= NDEV || !devsw[f->f_major].write)
            return -1;
        r = devsw[f->f_major].write(1, addr, n);
    } else if (f->f_type == FD_REG) {
        r = vfs_fd_write(f, addr, n);
    } else {
        r = -1;
    }
    return r;
}

int filewriteat(struct file *f, uint64 addr, int n, uint64 offset) {
    return vfs_fd_writeat(f, addr, n, offset);
}

int filereadat(struct file *f, uint64 addr, int n, uint64 offset) {
    return vfs_fd_readat(f, addr, n, offset);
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
