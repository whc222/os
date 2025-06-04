#include "types.h"
#include "riscv.h"
#include "defs.h"
#include <ext4.h> // 包含 ext4_mount, ext4_device_register 等函数声明
#include <ext4_errno.h> // 包含 EOK, ENOMEM 等错误码

extern struct ext4_blockdev xv6_fs_disk_dev;
extern const struct ext4_lock xv6_os_lock_for_lwext4_mp;

void test_lwext4_mount_and_stats(void) {
    printf("--- 开始 lwext4 核心集成测试 ---\n");

    const char *dev_name_lwext4 = "virtio_fs_img"; 
    int ret;

    printf("注册块设备 '%s'...\n", dev_name_lwext4);
    ret = ext4_device_register(&xv6_fs_disk_dev, dev_name_lwext4); 
    if (ret != EOK && ret != EEXIST) { 
        printf("ext4_device_register 失败: %d\n", ret);
        panic("device_register failed in test");
    }
    printf("ext4_device_register 成功 (或已注册) for '%s'\n", dev_name_lwext4);

    const char *mount_point_internal_name = "/e4root/"; 
    int read_only = 0; 

    printf("尝试挂载 '%s' 到 lwext4 内部路径 '%s'...\n", dev_name_lwext4, mount_point_internal_name);
    ret = ext4_mount(dev_name_lwext4, mount_point_internal_name, read_only);

    if (ret == EOK) {
        printf("ext4_mount 成功!\n");

        printf("设置挂载点锁...\n");
        ret = ext4_mount_setup_locks(mount_point_internal_name, &xv6_os_lock_for_lwext4_mp); 
        if (ret != EOK) {
            printf("ext4_mount_setup_locks 失败: %d\n", ret);
        } else {
            printf("ext4_mount_setup_locks 设置成功.\n");
        }

        struct ext4_mount_stats stats;
        printf("获取文件系统统计信息...\n");
        ret = ext4_mount_point_stats(mount_point_internal_name, &stats);
        if (ret == EOK) {
            printf("lwext4 FS 统计信息 (来自 '%s'):\n", mount_point_internal_name);
            printf("  总 inode 数: %u\n", stats.inodes_count);
            printf("  空闲 inode 数: %u\n", stats.free_inodes_count);
            printf("  总块数 (逻辑): %lu\n", (unsigned long)stats.blocks_count); 
            printf("  空闲块数 (逻辑): %lu\n", (unsigned long)stats.free_blocks_count); 
            printf("  逻辑块大小: %u\n", stats.block_size);
            char volname[17]; 
            memmove(volname, stats.volume_name, 16); 
            volname[16] = 0;                         
            printf("  卷标: '%s'\n", volname);
        } else {
            printf("ext4_mount_point_stats 失败: %d\n", ret);
        }

    } else {
        printf("ext4_mount 失败: 返回错误码 %d. ", ret);
        // 使用 ext4_errno.h 中定义的标准错误码进行判断
        if(ret == ENOMEM) {
            printf("(原因: 内存分配失败 - kalloc_lwext4 可能返回0)\n");
        } else if(ret == EIO) {
            printf("(原因: 磁盘I/O错误 - 可能是超级块读取错误或CRC校验失败)\n");
        } else if(ret == ENOTSUP) {
            printf("(原因: 不支持的操作/特性 - 可能是文件系统特性不被lwext4配置支持, 或非ext4文件系统)\n");
        } else if(ret == EINVAL) {
            printf("(原因: 无效参数 - 可能是超级块数据无效或设备问题)\n");
        } else if(ret == ENODEV) {
            printf("(原因: 找不到设备 - 设备名 '%s' 未正确注册或注册失败)\n", dev_name_lwext4);
        }
        // 你可能需要通过在 lwext4 内部加打印来确认特定失败场景返回哪个 E... 错误码
        else {
            printf("(未知错误原因，错误码: %d)\n", ret);
        }
        panic("mount failed in test");
    }
    printf("--- lwext4 核心集成测试结束 ---\n");
}