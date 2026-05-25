#include "types.h"
#include "defs.h"
#include "fs/vfs/fs.h"
#include "fs/vfs_fat_ext.h"

// FAT32 filesystem ops — stub (FAT32 source files not yet committed to repo)

static int fat_mount(struct filesystem *fs, unsigned long rwflag, void *data) { return -1; }
static int fat_umount(struct filesystem *fs) { return -1; }

struct filesystem_op fat32_fs_op = {
    .mount  = fat_mount,
    .umount = fat_umount,
    // All other ops are NULL — VFS wrappers check before calling
};

int vfs_fat_init(void) { return 0; }
