// kernel/sysfile.c (或者 kernel/sysext4.c，记得在 defs.h 中声明 sys_mount_ext4fs)

#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include <lock/lock.h>
#include "proc/proc.h" // For myproc() if needed, and argstr/argint
#include <fs/vfs/fs.h>
#include <fs/buf.h>
// lwext4 includes - 确保路径正确
#include <ext4_config.h>
#include <ext4_blockdev.h>
#include <ext4_errno.h>
#include <ext4.h>      // For ext4_mount, ext4_device_register etc.
#include <ext4_super.h> // For struct ext4_sblock (though not directly used here)

// 全局的 lwext4 块设备实例和锁实例 (假设它们定义在其他文件并通过 extern 声明)
extern struct ext4_blockdev xv6_fs_disk_dev; // 定义在 ext4_xv6_bdif.c
extern const struct ext4_lock xv6_os_lock_for_lwext4_mp; // 定义在 ext4_xv6_locks.c

// 系统调用实现
// int mount_ext4fs(const char *source_spec_user, const char *target_vfs_path_user, 
//                  const char *fstype_user, int flags_user);
uint64
sys_mount_ext4fs(void) {
    char target_vfs_path[MAXPATH]; // 将来用户指定的 VFS 挂载点 (现在未使用)
    int ret;

    // ---- 硬编码参数以测试挂载第二个磁盘 (my_test_ext4.img) ----
    // 1. 确保 xv6_fs_disk_dev.bdif->p_user 在 ext4_xv6_bdif.c 中已设为 (void*)2
    // 2. 确保 xv6_bdif_open 中计算的磁盘大小是 my_test_ext4.img 的大小 (例如20MB)

    const char *lwext4_dev_name_for_disk2 = "ext4_test_disk"; // 给 dev=2 在 lwext4 内部起的名字
    const char *lwext4_internal_mp_for_disk2 = "/mnt_e4_d2/";   // lwext4 内部挂载点名
    int lwext4_read_only_flag = 0; 

    // 从用户空间获取 target_vfs_path (如果需要与 VFS 集成)
    // if(argstr(0, target_vfs_path, MAXPATH) < 0) // 假设第一个参数是 target VFS path
    //    return -1;
    // 为了简单，我们先不处理用户传入的 target_vfs_path
    safestrcpy(target_vfs_path, "/vfs_placeholder_ext4", MAXPATH); // 只是一个占位符


    printf("sys_mount_ext4fs: 开始执行 (目标 dev=%p)...\n", xv6_fs_disk_dev.bdif->p_user);
    printf("  (硬编码) lwext4 设备名: '%s', lwext4 内部挂载点: '%s'\n",
           lwext4_dev_name_for_disk2, lwext4_internal_mp_for_disk2);

    printf("  注册块设备 '%s' (对应 xv6 dev %p)...\n", lwext4_dev_name_for_disk2, xv6_fs_disk_dev.bdif->p_user);
    ret = ext4_device_register(&xv6_fs_disk_dev, lwext4_dev_name_for_disk2);
    if (ret != EOK && ret != EEXIST) { 
        printf("sys_mount_ext4fs: ext4_device_register 失败: %d\n", ret);
        return (uint64)-1; 
    }
    printf("  ext4_device_register 成功 (或已注册) for '%s'\n", lwext4_dev_name_for_disk2);

    printf("  调用 ext4_mount (lwext4内部路径 '%s')...\n", lwext4_internal_mp_for_disk2);
    ret = ext4_mount(lwext4_dev_name_for_disk2, lwext4_internal_mp_for_disk2, lwext4_read_only_flag);
    if (ret != EOK) {
        printf("sys_mount_ext4fs: ext4_mount 失败: %d. ", ret);
        // ... (错误原因打印) ...
        if(ret == ENOMEM) printf("(原因: 内存分配失败)\n");
        else if(ret == EIO) printf("(原因: 磁盘IO错误/超级块CRC校验失败)\n");
        else if(ret == ENOTSUP) printf("(原因: 不支持的特性/非ext4文件系统/镜像大小不匹配)\n"); // 添加了镜像大小不匹配的可能
        else if(ret == EINVAL) printf("(原因: 无效参数/超级块数据无效)\n");
        else if(ret == ENODEV) printf("(原因: 找不到设备 '%s')\n", lwext4_dev_name_for_disk2);
        else printf("(未知错误 %d)\n", ret);
        return (uint64)-1; 
    }
    printf("  ext4_mount 成功!\n");

    printf("  设置挂载点锁 for '%s'...\n", lwext4_internal_mp_for_disk2);
    ret = ext4_mount_setup_locks(lwext4_internal_mp_for_disk2, &xv6_os_lock_for_lwext4_mp);
    if (ret != EOK) {
        printf("sys_mount_ext4fs: ext4_mount_setup_locks 失败: %d\n", ret);
        ext4_umount(lwext4_internal_mp_for_disk2); 
        return (uint64)-1;
    }
    printf("  ext4_mount_setup_locks 设置成功.\n");

    struct ext4_mount_stats stats;
    printf("  获取文件系统统计信息 for '%s'...\n", lwext4_internal_mp_for_disk2);
    ret = ext4_mount_point_stats(lwext4_internal_mp_for_disk2, &stats);
    if (ret == EOK) {
        printf("  lwext4 FS 统计信息 (来自 '%s' - 对应 xv6 dev %p):\n", 
            lwext4_internal_mp_for_disk2, xv6_fs_disk_dev.bdif->p_user);
        printf("    总 inode 数: %u\n", stats.inodes_count);
        printf("    空闲 inode 数: %u\n", stats.free_inodes_count);
        printf("    总块数 (逻辑): %lu\n", (unsigned long)stats.blocks_count); 
        printf("    空闲块数 (逻辑): %lu\n", (unsigned long)stats.free_blocks_count); 
        printf("    逻辑块大小: %u\n", stats.block_size);
        char volname[17]; 
        memmove(volname, stats.volume_name, 16); 
        volname[16] = 0;                         
        printf("    卷标: '%s'\n", volname);
    } else {
        printf("  ext4_mount_point_stats 失败: %d\n", ret);
    }

    printf("  sys_mount_ext4fs: TODO - 在 VFS 中记录挂载点映射 (例如, xv6路径 '%s' -> lwext4实例 '%s')\n",
           target_vfs_path, lwext4_internal_mp_for_disk2); // 使用 target_vfs_path (如果从用户获取)

    printf("sys_mount_ext4fs: 执行完毕，返回成功。\n");
    return 0; 
}