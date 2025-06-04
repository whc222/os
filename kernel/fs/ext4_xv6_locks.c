// kernel/fs/lwext4/ext4_xv6_locks.c

#include "types.h"
#include "riscv.h"
#include <lock/lock.h> 
#include "defs.h"
#include <ext4.h> // 包含 struct ext4_lock 的定义

// --- 全局锁实例 ---
// 实际的 xv6 自旋锁，将用于所有受 EXT4_MP_LOCK 保护的操作。
static struct spinlock g_lwext4_global_critical_section_lock;

// --- 回调函数的实现 ---
// 注意：这些函数现在不接受参数，直接操作全局锁。
static void xv6_global_mp_lock_acquire(void) {
    acquire(&g_lwext4_global_critical_section_lock);
}

static void xv6_global_mp_lock_release(void) {
    // 可选：检查当前核心是否持有锁
    // if(!holding(&g_lwext4_global_critical_section_lock))
    //   panic("xv6_global_mp_lock_release: not holding lock");
    release(&g_lwext4_global_critical_section_lock);
}

// 这是将传递给 ext4_mount_setup_locks 的 const struct ext4_lock* 实例。
const struct ext4_lock xv6_os_lock_for_lwext4_mp = {
    .lock = xv6_global_mp_lock_acquire,   // 函数指针类型匹配 void (*)(void)
    .unlock = xv6_global_mp_lock_release  // 函数指针类型匹配 void (*)(void)
    // 没有 user_ptr 成员了
};

// --- 初始化函数 ---
void kheap_lwext4_locks_init(void) {
    initlock(&g_lwext4_global_critical_section_lock, "lwext4_global_cs");
    printf("kheap_lwext4_locks_init: lwext4 全局临界区锁已初始化。\n");
}