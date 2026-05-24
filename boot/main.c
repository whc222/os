#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "hal/arch.h"
#include "defs.h"
#include "fs/vfs/file.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/inode.h"
#include "fs/vfs_ext4_ext.h"
#include "lib/sbi.h"
#include "hal/arch.h"
#include "hal/uart.h"
#include "hal/intr.h"

volatile static int started = 0;
volatile static int boot_hart = -1;  // 用于存储引导核心的HART ID

#define SPRINGOS_RISCV_COLOR "\033[95m"
#define SPRINGOS_LOONGARCH_COLOR "\033[92m"

static void print_banner_line(const char *color, char *line) {
    printf_highlight(color, "%s", line);
}

void print_springos_banner(void) {
    printf("\n");
    print_banner_line(SPRINGOS_RISCV_COLOR, "  ____             _             ___  ____  \n");
    print_banner_line(SPRINGOS_RISCV_COLOR, " / ___| _ __  _ __(_)_ __   __ _/ _ \\/ ___| \n");
    print_banner_line(SPRINGOS_RISCV_COLOR, " \\___ \\| '_ \\| '__| | '_ \\ / _` | | | \\___ \\ \n");
    print_banner_line(SPRINGOS_RISCV_COLOR, "  ___) | |_) | |  | | | | | (_| | |_| |___) |\n");
    print_banner_line(SPRINGOS_RISCV_COLOR, " |____/| .__/|_|  |_|_| |_|\\__, |\\___/|____/ \n");
    print_banner_line(SPRINGOS_RISCV_COLOR, "       |_|                 |___/             \n");
    print_banner_line(SPRINGOS_RISCV_COLOR, "             RISC-V boot\n");
    printf("\n");
}

void print_springos_banner2(void) {
    printf("\n");
    print_banner_line(SPRINGOS_LOONGARCH_COLOR, "  ____             _             ___  ____  \n");
    print_banner_line(SPRINGOS_LOONGARCH_COLOR, " / ___| _ __  _ __(_)_ __   __ _/ _ \\/ ___| \n");
    print_banner_line(SPRINGOS_LOONGARCH_COLOR, " \\___ \\| '_ \\| '__| | '_ \\ / _` | | | \\___ \\ \n");
    print_banner_line(SPRINGOS_LOONGARCH_COLOR, "  ___) | |_) | |  | | | | | (_| | |_| |___) |\n");
    print_banner_line(SPRINGOS_LOONGARCH_COLOR, " |____/| .__/|_|  |_|_| |_|\\__, |\\___/|____/ \n");
    print_banner_line(SPRINGOS_LOONGARCH_COLOR, "       |_|                 |___/             \n");
    print_banner_line(SPRINGOS_LOONGARCH_COLOR, "           LoongArch boot\n");
    printf("\n");
}

// start() jumps here in supervisor mode on all CPUs.
void main() {
    int hartid = cpuid();

    // 第一个进入main函数的hart将成为引导核心
    // 使用原子操作设置boot_hart
    if (__sync_bool_compare_and_swap(&boot_hart, -1, hartid)) {
#ifdef RISCV
        // 这是引导核心
        hal_arch_init();         // register all platform ops FIRST
        consoleinit();
        printfinit();
        printf("\n");
        print_springos_banner();
        printf("\n");
        kinit();         // physical page allocator
        kvminit();       // create kernel page table
        kvminithart();   // turn on paging
        procinit();      // process table
        futex_init();    // futex synchronization
        trapinit();      // trap vectors
        trapinithart();  // install kernel trap vector
        hal_intr_get()->init();  // init PLIC interrupt controller
        plicinithart();          // per-hart PLIC setup (still direct call)

        init_fs_table();  // fs_table init
        binit();          // buffer cache
        fileinit();       // file table
        inodeinit();      // inode table

        vfs_ext4_init();     // 初始化lwext4
        
        virtio_disk_init();  // emulated hard disk

        userinit();  // first user process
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
#elif defined(LOONGARCH)
        // Early debug: write 'X' directly to UART to confirm we reach main()
        { volatile unsigned char *tmp = (volatile unsigned char *)(0x9fe001e0UL); *tmp = 'L'; *tmp = 'A'; *tmp = '\n'; }
        hal_arch_init();       // register all platform ops FIRST
        consoleinit();
        printfinit();
        printf("\n");
        print_springos_banner2();
        printf("\n");

        virtio_probe();

        apic_init();           // LS7A1000 interrupt controller (LA-specific)
        hal_intr_get()->init(); // init ExtIOI interrupt controller
        trapinit();     // trap vectors

        kinit();        // physical page allocator
        kvminit();      // create kernel page table
        kvminithart();  // turn on paging
        procinit();     // process table
        futex_init();   // futex synchronization

        init_fs_table();  // fs_table init
        binit();          // buffer cache
        fileinit();       // file table
        inodeinit();      // inode table

        vfs_ext4_init();     // 初始化lwext4
        virtio_disk_init();  // emulated hard disk

        userinit();  // first user process
        __sync_synchronize();
        started = 1;
#endif
    } else {
#ifdef RISCV
        // 从CPU仍然需要等待启动标志，确保主CPU已完成初始化
        while (started == 0);
        __sync_synchronize();
        printf("hart %d starting\n", hartid);
        kvminithart();   // turn on paging
        trapinithart();  // install kernel trap vector
        plicinithart();  // ask PLIC for device interrupts
#endif
    }

    scheduler();
}
