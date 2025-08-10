#ifdef VF2

//
// ramdisk that uses embedded filesystem image
// 替代 virtio-blk 驱动，用于 VF2 上板
//

#include "types.h"
#include "platform.h" 
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "lock/lock.h"
#include "fs/vfs/fs.h"
#include "fs/buf.h"

// 这个头文件将由构建脚本自动生成
#include "ramdisk_img.h"

#define RAMDISK_SIZE (ramdisk_img_len / BSIZE)

void ramdisk_init(void) {
    // RAMDisk 不需要初始化硬件
    printf("ramdisk: using embedded filesystem image (%d bytes, %d blocks)\n", 
           ramdisk_img_len, RAMDISK_SIZE);
}

void ramdisk_rw(struct buf *b, int write) {
    if (!holdingsleep(&b->lock)) panic("ramdisk_rw: buf not locked");
    if (b->blockno >= RAMDISK_SIZE) {
        printf("ramdisk_rw: block number %d too big (max %d)\n", b->blockno, RAMDISK_SIZE);
        panic("ramdisk_rw");
    }
    static int rd_dbg = 0, wr_dbg = 0;
    if (!write && rd_dbg < 8) {
        printf("ramdisk_rd: block=%d\n", b->blockno);
        rd_dbg++;
    }
    if (write && wr_dbg < 8) {
        printf("ramdisk_wr: block=%d\n", b->blockno);
        wr_dbg++;
    }
    int offset = b->blockno * BSIZE;
    char *addr = (char *)ramdisk_img + offset;
    if (write) {
        memmove(addr, b->data, BSIZE);
    } else {
        memmove(b->data, addr, BSIZE);
    }
}

#endif