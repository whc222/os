#pragma once

#include "types.h"

struct vfs_fat_blockdev {
    int dev;           // VFS device number for bread/bget/bwrite
    uint32 part_start; // starting sector of FAT32 partition
};

struct vfs_fat_blockdev *vfs_fat_blockdev_create(int dev, uint32 part_start);
void vfs_fat_blockdev_destroy(struct vfs_fat_blockdev *bdev);

int fat_block_read(struct vfs_fat_blockdev *bdev, void *buf, uint32 sector, uint32 count);
int fat_block_write(struct vfs_fat_blockdev *bdev, const void *buf, uint32 sector, uint32 count);
