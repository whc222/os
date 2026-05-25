#pragma once

#include "types.h"
#include "fs/buf.h"

struct hal_blkdev_ops {
    void (*init)(void);
    int  (*read)(uint32 blk_id, void *buf, uint32 blk_cnt);
    int  (*write)(uint32 blk_id, const void *buf, uint32 blk_cnt);
    void (*intr_handler)(void);
    void (*rw)(struct buf *b, int write);
};

void hal_blkdev_register(const struct hal_blkdev_ops *ops);
const struct hal_blkdev_ops *hal_blkdev_get(void);
