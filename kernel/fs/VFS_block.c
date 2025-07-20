#include "fs/vfs_ext4_blockdev_ext.h"

#include "types.h"
#include "platform.h"
#include "defs.h"
#include "lib/list.h"
#include "lock/lock.h"
#include "fs/vfs/fs.h"
#include "fs/buf.h"
#include "dev/virtio.h"
#include "fs/ext4/ext4.h"
#include "fs/ext4/ext4_blockdev.h"
#include "fs/ext4/ext4_errno.h"
#include "fs/ext4/misc/queue.h"

static int blockdev_lock(struct ext4_blockdev *bdev);
static int blockdev_unlock(struct ext4_blockdev *bdev);
static int blockdev_open(struct ext4_blockdev *bdev);
static int blockdev_read(struct ext4_blockdev *bdev, void *buf, uint64_t blk_id, uint32_t blk_cnt);
static int blockdev_write(struct ext4_blockdev *bdev, const void *buf, uint64_t blk_id, uint32_t blk_cnt);
static int blockdev_close(struct ext4_blockdev *bdev);

struct ext4_blockdev_iface biface;
struct vfs_ext4_blockdev bvbdev;

struct vfs_ext4_blockdev *vfs_ext4_blockdev_from_bd(struct ext4_blockdev *bdev) {
    if (bdev == NULL) {
        return NULL;
    }
    return container_of(bdev, struct vfs_ext4_blockdev, bd);
}

static int vfs_ext4_blockdev_init(struct vfs_ext4_blockdev *vbdev, int dev) {
    uint8_t *ph_bbuf = NULL;
    struct ext4_blockdev *bd = NULL;
    struct ext4_blockdev_iface *iface = &biface;

    if (vbdev) {
        vbdev->dev = dev;

        bd = &vbdev->bd;
        bd->bdif = iface;
        bd->part_offset = 0;
        bd->part_size = 4ULL * 1024 * 1024 * 1024;  // 4GB to match sdcard-rv.img size
        ph_bbuf = &vbdev->ph_bbuf[0];

        iface->lock = blockdev_lock;
        iface->unlock = blockdev_unlock;
        iface->open = blockdev_open;
        iface->bread = blockdev_read;
        iface->bwrite = blockdev_write;
        iface->close = blockdev_close;

        iface->ph_bsize = BSIZE;
        iface->ph_bbuf = ph_bbuf;
        iface->ph_bcnt = bd->part_size / (uint64)bd->bdif->ph_bsize;

        printf("vfs_ext4_blockdev_init: ph_bsize=%d, ph_bcnt=%ld\n", iface->ph_bsize,
               iface->ph_bcnt);
    }
    return EOK;
}

struct vfs_ext4_blockdev *vfs_ext4_blockdev_create(int dev) {
    struct vfs_ext4_blockdev *vbdev = &bvbdev;
    if (vbdev == NULL) {
        return NULL;
    }
    int r = vfs_ext4_blockdev_init(vbdev, dev);
    if (r != EOK) {
        printf("vfs_ext4_blockdev_init failed: %d\n", r);
        return NULL;
    }
    r = ext4_device_register(&vbdev->bd, DEV_NAME);
    if (r != EOK) {
        printf("ext4_device_register failed: %d\n", r);
        return NULL;
    }
    return vbdev;
}

int vfs_ext4_blockdev_destroy(struct vfs_ext4_blockdev *vbdev) {
    if (vbdev == NULL) return -EINVAL;
    return EOK;
}

static int blockdev_lock(struct ext4_blockdev *bdev) { return EOK; }

static int blockdev_unlock(struct ext4_blockdev *bdev) { return EOK; }

static int blockdev_open(struct ext4_blockdev *bdev) { return EOK; }

static int blockdev_close(struct ext4_blockdev *bdev) { return EOK; }

static int blockdev_read(struct ext4_blockdev *bdev, void *buf, uint64_t blk_id, uint32_t blk_cnt) {
    uint64 buf_ptr = (uint64)buf;
    for (int i = 0; i < blk_cnt; i++) {
        struct buf *b = bread(0, blk_id + i);
        memmove((void *)buf_ptr, b->data, BSIZE);
        buf_ptr += BSIZE;
        brelse(b);
    }
    return EOK;
}

static int blockdev_write(struct ext4_blockdev *bdev, const void *buf, uint64_t blk_id,
                          uint32_t blk_cnt) {
    uint64 buf_ptr = (uint64)buf;
    for (int i = 0; i < blk_cnt; i++) {
        struct buf *b = bget(0, blk_id + i);
        memmove(b->data, (void *)buf_ptr, BSIZE);
        bwrite(b);
        buf_ptr += BSIZE;
        brelse(b);
    }
    return EOK;
}
