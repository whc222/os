#include "types.h"
#include "platform.h"
#include "defs.h"
#include "memlayout.h"
#include "lock/lock.h"
#include "fs/vfs/fs.h"
#include "fs/buf.h"
#include "fs/vfs_fat_blockdev_ext.h"
#include "kalloc.h"

struct vfs_fat_blockdev *vfs_fat_blockdev_create(int dev, uint32 part_start)
{
    struct vfs_fat_blockdev *bdev = kmalloc(sizeof(struct vfs_fat_blockdev));
    if (!bdev) return NULL;
    bdev->dev = dev;
    bdev->part_start = part_start;
    return bdev;
}

void vfs_fat_blockdev_destroy(struct vfs_fat_blockdev *bdev)
{
    if (bdev) kfree(bdev);
}

int fat_block_read(struct vfs_fat_blockdev *bdev, void *buf, uint32 sector, uint32 count)
{
    uint32 real_sector = bdev->part_start + sector;
    uint32 i;

    for (i = 0; i < count; i++) {
        struct buf *b = bread(bdev->dev, real_sector + i);
        if (!b) return -1;
        memmove((char *)buf + i * BSIZE, b->data, BSIZE);
        brelse(b);
    }
    return 0;
}

int fat_block_write(struct vfs_fat_blockdev *bdev, const void *buf, uint32 sector, uint32 count)
{
    uint32 real_sector = bdev->part_start + sector;
    uint32 i;

    for (i = 0; i < count; i++) {
        struct buf *b = bget(bdev->dev, real_sector + i);
        if (!b) return -1;
        memmove(b->data, (const char *)buf + i * BSIZE, BSIZE);
        bwrite(b);
        brelse(b);
    }
    return 0;
}
