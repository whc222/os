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
    if (b->blockno >= RAMDISK_SIZE) {
        printf("ramdisk_rw: block number %d too big (max %d)\n", b->blockno, RAMDISK_SIZE);
        panic("ramdisk_rw");
    }
    
    uint64 offset = b->blockno * BSIZE;
    char *addr = (char *)ramdisk_img + offset;
    
    if (write) {
        // 写入 ramdisk
        memmove(addr, b->data, BSIZE);
    } else {
        // 从 ramdisk 读取
        memmove(b->data, addr, BSIZE);
    }
}

#endif