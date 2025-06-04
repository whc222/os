#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"
#include "lib/sbi.h"

volatile static int started = 0;
volatile static int boot_hart = -1; // 用于存储引导核心的HART ID

// start() jumps here in supervisor mode on all CPUs.
void
main()
{
  int hartid = cpuid();
  
  // 第一个进入main函数的hart将成为引导核心
  // 使用原子操作设置boot_hart
  if(__sync_bool_compare_and_swap(&boot_hart, -1, hartid)) {
    // 这是引导核心
    consoleinit();
    printfinit();
    printf("\n");
    printf("xv6 kernel is booting\n");
    printf("\n");
    kinit();         // physical page allocator
    kvminit();       // create kernel page table
    kvminithart();   // turn on paging
    procinit();      // process table
    trapinit();      // trap vectors
    trapinithart();  // install kernel trap vector
    plicinit();      // set up interrupt controller
    plicinithart();  // ask PLIC for device interrupts
    binit();         // buffer cache
    iinit();         // inode table
    fileinit();      // file table
    virtio_disk_init(); // emulated hard disk
    printf("Initializing lwext4 components...\n");
    kheap_lwext4_init();
    // test_kheap_lwext4();
    kheap_lwext4_locks_init();
    // test_lwext4_mount_and_stats(); // 4. 运行挂载和统计测试
    printf("lwext4 component initialization and tests finished.\n");
    userinit();      // first user process
    __sync_synchronize();

    // 启动其他CPU核心，跳过引导核心自身
    for (int i = 0; i < NCPU; i++) {
      if (i != hartid) {
        // 使用SBI调用启动其他核心，起始地址是0x80200000
        SBI_HART_START(i, 0x80200000, 0);
      }
    }

    __sync_synchronize();
    started = 1;
  } else {
    // 从CPU仍然需要等待启动标志，确保主CPU已完成初始化
    while(started == 0)
      ;
    __sync_synchronize();
    printf("hart %d starting\n", hartid);
    kvminithart();    // turn on paging
    trapinithart();   // install kernel trap vector
    plicinithart();   // ask PLIC for device interrupts
  }

  scheduler();        
}
