#include "types.h"
#include "riscv.h"
#include "defs.h"     // For printf, panic, kalloc_lwext4, kfree_lwext4, memmove, strncpy
#include "param.h"    // For BSIZE
#include <lock/lock.h> // For struct spinlock, initlock, acquire, release
#include <fs/vfs/fs.h>      // For BSIZE (redundant if param.h has it)
#include <fs/buf.h>     // For struct buf, bread, bwrite, brelse

// lwext4 includes - 确保这些路径在你的项目中是正确的
#include <ext4_config.h>   // Crucial: ensure this includes kernel defs.h or types.h for uint etc.
#include <ext4_blockdev.h> // Defines struct ext4_blockdev and ext4_blockdev_iface
#include <ext4_errno.h>    // Defines EOK, EINVAL, ENOMEM, EIO etc.

// --- 前向声明我们的 bdif 函数 ---
static int xv6_bdif_open(struct ext4_blockdev *bdev);
static int xv6_bdif_close(struct ext4_blockdev *bdev);
static int xv6_bdif_bread(struct ext4_blockdev *bdev, void *buf, uint64 blk_id, uint32 blk_cnt);
static int xv6_bdif_bwrite(struct ext4_blockdev *bdev, const void *buf, uint64 blk_id, uint32 blk_cnt);
// lock/unlock 在此层级通常不需要，virtio_disk.c 和 bio.c 有自己的锁
// static int xv6_bdif_lock(struct ext4_blockdev *bdev) { return EOK; }
// static int xv6_bdif_unlock(struct ext4_blockdev *bdev) { return EOK; }


// --- 我们接口实现的全局实例 ---
// ext4_blockdev->bdif 将指向这个结构体
static struct ext4_blockdev_iface xv6_virtio_iface = {
    .open = xv6_bdif_open,
    .close = xv6_bdif_close,
    .bread = xv6_bdif_bread,
    .bwrite = xv6_bdif_bwrite,
    .lock = 0, 
    .unlock = 0,
    .ph_bsize = 0,      // 将在 open 中设置
    .ph_bcnt = 0,       // 将在 open 中设置
    .ph_bbuf = 0,       // 将在 open 中分配
    .ph_refctr = 0,     // 由 lwext4 管理
    .p_user = (void*)1, // 假设 xv6 的 dev 1 用于 fs.img (比赛主测试盘)
    .bread_ctr = 0,     // 由 lwext4 管理
    .bwrite_ctr = 0     // 由 lwext4 管理
};

// --- 全局 ext4_blockdev 实例 ---
// 这个结构体将传递给 ext4_device_register
struct ext4_blockdev xv6_fs_disk_dev = { // 命名清晰，表示用于比赛的 fs.img
    .bdif = &xv6_virtio_iface, 
    .part_offset = 0,          // 假设 fs.img 是一个从设备偏移0开始的完整分区
    .part_size = 0,            // 将在 open 和 ext4_block_set_lb_size 中更新
    .bc = 0,                   // 块缓存，将由 ext4_block_bind_bcache 设置
    .lg_bsize = 0,             // 逻辑块大小，将由 ext4_block_set_lb_size 设置
    .lg_bcnt = 0,              // 将由 ext4_block_set_lb_size 设置
    .cache_write_back = 0,     // 由 lwext4 管理
    .fs = 0,                   // 由 lwext4 管理
    // user_ptr 在 struct ext4_blockdev 中不存在，我们使用 bdif->p_user
};

// 如果你需要支持可选的 disk.img (假设它在 xv6 中是 dev 2)
// struct ext4_blockdev_iface xv6_user_virtio_iface = { /* ... similar setup ... .p_user = (void*)2 */ };
// struct ext4_blockdev xv6_user_disk_dev = { .bdif = &xv6_user_virtio_iface, /* ... */ };


// --- bdif 函数的实现 ---

static int xv6_bdif_open(struct ext4_blockdev *bdev) {
    if (!bdev || !bdev->bdif) return EINVAL; // 使用来自 ext4_errno.h 的 EINVAL

    struct ext4_blockdev_iface *bdif = bdev->bdif;
    uint xv6_device_id = (uintptr_t)(bdif->p_user); // 使用 uintptr_t 来安全地转换指针为整数

    // 设置物理块大小 (xv6 的 BSIZE)
    bdif->ph_bsize = BSIZE;

    // 为未对齐的读写操作分配缓冲区 (ext4_block_readbytes/writebytes 将使用此缓冲区)
    if (!bdif->ph_bbuf) { // 只在第一次 open 时分配 (如果 ph_refctr 逻辑正确)
        bdif->ph_bbuf = kalloc_lwext4(bdif->ph_bsize);
        if (!bdif->ph_bbuf) {
            printf("xv6_bdif_open (dev %d): 分配 ph_bbuf 失败\n", xv6_device_id);
            return ENOMEM; // 使用来自 ext4_errno.h 的 ENOMEM
        }
    }
    
    // 确定物理块总数 (整个磁盘以 BSIZE 为单位的块数)
    // 对于 4GB 镜像和 BSIZE=1024: 4 * 1024 * 1024 * 1024 / 1024 = 4 * 1024 * 1024
    uint64 disk_img_bytes = (uint64)20 * 1024 * 1024; // 对应 4GB fs.img
    bdif->ph_bcnt = disk_img_bytes / bdif->ph_bsize;

    // bdev->part_offset 已经在全局实例中设为 0
    // bdev->part_size 将会由 lwext4 根据超级块信息，通过 ext4_block_set_lb_size 来精确设置。
    // 这里可以先根据物理设备能力设置一个上限，覆盖整个设备。
    bdev->part_size = bdif->ph_bcnt * bdif->ph_bsize; 

    printf("xv6_bdif_open: dev_id (xv6): %d\n", xv6_device_id);
    printf("  物理块大小=%u, 物理块总数=%lu, 初始分区(设备)大小=%lu\n", // 使用 %lu for uint64
           bdif->ph_bsize, (unsigned long)bdif->ph_bcnt, (unsigned long)bdev->part_size);
    printf("  ph_bbuf 分配/位于 %p\n", bdif->ph_bbuf);
    
    return EOK; // 使用来自 ext4_errno.h 的 EOK
}

static int xv6_bdif_close(struct ext4_blockdev *bdev) {
    if (!bdev || !bdev->bdif) return EINVAL;
    struct ext4_blockdev_iface *bdif = bdev->bdif;
    uint xv6_device_id = (uintptr_t)(bdif->p_user);

    printf("xv6_bdif_close: dev_id (xv6): %d\n", xv6_device_id);
    // ph_bbuf 的释放由 ext4_block_fini 触发，当 ph_refctr 降为0时。
    // 我们这里不需要显式释放，除非 lwext4 的 refctr 逻辑不管理 bdif->ph_bbuf 的生命周期。
    // 根据 ext4_blockdev.c，open/close 管理 ph_refctr，所以 ph_bbuf 应该在 open 中分配，
    // 并在最后一个 close (当 ph_refctr 变为0) 后由调用者（或这里的 close）释放。
    // 为了简单和匹配 ext4_blockdev.c 中 ph_refctr 的逻辑，这里不释放 ph_bbuf。
    // ph_bbuf 的分配/释放在 ph_refctr 为0时由 ext4_block_init/fini 之外的逻辑处理更清晰，
    // 或者 open/close 直接管理（如果 ph_refctr 只是针对 open/close 调用次数）。
    // 当前的 ext4_blockdev.c 似乎是期望 open/close 配对，refctr 控制整体。
    // 让我们假设 ph_bbuf 在 refctr 为 0 的 close 中被释放，或者由 ext4_block_fini 间接管理。
    // 为确保，如果 ph_refctr 在这里可以检查，并且为0，则释放。
    // 然而，ext4_block_fini 会在 bdif->close 之前递减 refctr。
    // 所以，如果 ph_refctr 在此为0（在被 fini 调用之后），说明是最后一次关闭。
    if (bdif->ph_refctr == 0 && bdif->ph_bbuf) { // 只有当这是最后一次关闭时才释放
        kfree_lwext4(bdif->ph_bbuf);
        bdif->ph_bbuf = 0;
        printf("  ph_bbuf 已释放 for dev %d\n", xv6_device_id);
    }
    return EOK;
}

static int xv6_bdif_bread(struct ext4_blockdev *bdev, void *buf, uint64 phy_blk_id, uint32 phy_blk_cnt) {
    printf("xv6_bdif_bread: TRYING TO READ dev %ld, phy_blk_id=%lu, phy_blk_cnt=%u, target_buf=%p\n",
           (uintptr_t)bdev->bdif->p_user, (unsigned long)phy_blk_id, phy_blk_cnt, buf);
    if (!bdev || !bdev->bdif || !buf) return EINVAL;
    
    uint xv6_device_id = (uintptr_t)(bdev->bdif->p_user);
    if (xv6_device_id == 0) {
        panic("xv6_bdif_bread: 无效的 xv6 设备 ID");
    }

    if (phy_blk_id + phy_blk_cnt > bdev->bdif->ph_bcnt) {
        printf("xv6_bdif_bread: 读越界 (dev %d, 起始块 %lu + 数量 %u > 总块数 %lu)\n",
                xv6_device_id, (unsigned long)phy_blk_id, phy_blk_cnt, (unsigned long)bdev->bdif->ph_bcnt);
        return ERANGE; // 或 EIO
    }

    // printf("xv6_bdif_bread: dev %d, 物理块号=%lu, 物理块数量=%u, 缓冲区=%p\n",
    //        xv6_device_id, (unsigned long)phy_blk_id, phy_blk_cnt, buf);

    struct buf *bp;
    char *current_dest_buf = (char*)buf;

    for (uint32 i = 0; i < phy_blk_cnt; ++i) {
        bp = bread(xv6_device_id, phy_blk_id + i); 
        if (!bp) {
            printf("xv6_bdif_bread: bread 调用失败，dev %d, 块号 %lu\n", xv6_device_id, (unsigned long)(phy_blk_id + i));
            return EIO; 
        }
        memmove(current_dest_buf, bp->data, bdev->bdif->ph_bsize);
        printf("  xv6_bdif_bread: Copied to lwext4_buf %p, data[0..15]:", current_dest_buf);
for(int k=0; k<16; ++k) printf(" %x", ((char*)current_dest_buf)[k] & 0xFF);
printf("\n");
        brelse(bp);
        current_dest_buf += bdev->bdif->ph_bsize;
    }
    return EOK;
}

static int xv6_bdif_bwrite(struct ext4_blockdev *bdev, const void *buf, uint64 phy_blk_id, uint32 phy_blk_cnt) {
    if (!bdev || !bdev->bdif || !buf) return EINVAL;

    uint xv6_device_id = (uintptr_t)(bdev->bdif->p_user);
    if (xv6_device_id == 0) {
        panic("xv6_bdif_bwrite: 无效的 xv6 设备 ID");
    }

    if (phy_blk_id + phy_blk_cnt > bdev->bdif->ph_bcnt) {
         printf("xv6_bdif_bwrite: 写越界 (dev %d, 起始块 %lu + 数量 %u > 总块数 %lu)\n",
                xv6_device_id, (unsigned long)phy_blk_id, phy_blk_cnt, (unsigned long)bdev->bdif->ph_bcnt);
        return ERANGE; // 或 EIO
    }
    
    // printf("xv6_bdif_bwrite: dev %d, 物理块号=%lu, 物理块数量=%u, 缓冲区=%p\n",
    //        xv6_device_id, (unsigned long)phy_blk_id, phy_blk_cnt, buf);

    struct buf *bp;
    const char *current_src_buf = (const char*)buf;

    for (uint32 i = 0; i < phy_blk_cnt; ++i) {
        bp = bread(xv6_device_id, phy_blk_id + i); 
        if (!bp) {
            printf("xv6_bdif_bwrite: bread 调用失败 (写操作前置)，dev %d, 块号 %lu\n", xv6_device_id, (unsigned long)(phy_blk_id + i));
            return EIO;
        }
        memmove(bp->data, current_src_buf, bdev->bdif->ph_bsize);
        bwrite(bp); 
        brelse(bp);
        current_src_buf += bdev->bdif->ph_bsize;
    }
    return EOK;
}