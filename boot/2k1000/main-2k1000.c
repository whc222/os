#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "defs.h"
#include "fs/vfs/file.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/inode.h"
#include "fs/vfs_ext4_ext.h"

void print_springos_banner2(void) {
    printf_highlight("\033[95m", "██████  ██▓███   ██▀███   ██▓ ███▄    █   ▄████  ▒█████    ██████ \n");
    printf_highlight("\033[95m", "▒██    ▒ ▓██░  ██▒▓██ ▒ ██▒▓██▒ ██ ▀█   █  ██▒ ▀█▒▒██▒  ██▒▒██    ▒ \n");
    printf_highlight("\033[95m", "░ ▓██▄   ▓██░ ██▓▒▓██ ░▄█ ▒▒██▒▓██  ▀█ ██▒▒██░▄▄▄░▒██░  ██▒░ ▓██▄   \n");
    printf_highlight("\033[95m", "  ▒   ██▒▒██▄█▓▒ ▒▒██▀▀█▄  ░██░▓██▒  ▐▌██▒░▓█  ██▓▒██   ██░  ▒   ██▒\n");
    printf_highlight("\033[95m", "▒██████▒▒▒██▒ ░  ░░██▓ ▒██▒░██░▒██░   ▓██░░▒▓███▀▒░ ████▓▒░▒██████▒▒\n");
    printf_highlight("\033[95m", "▒ ▒▓▒ ▒ ░▒▓▒░ ░  ░░ ▒▓ ░▒▓░░▓  ░ ▒░   ▒ ▒  ░▒   ▒ ░ ▒░▒░▒░ ▒ ▒▓▒ ▒ ░\n");
    printf_highlight("\033[95m", "░ ░▒  ░ ░░▒ ░       ░▒ ░ ▒░ ▒ ░░ ░░   ░ ▒░  ░   ░   ░ ▒ ▒░ ░ ░▒  ░ ░\n");
    printf_highlight("\033[95m", "░  ░  ░  ░░         ░░   ░  ▒ ░   ░   ░ ░ ░ ░   ░ ░ ░ ░ ▒  ░  ░  ░  \n");
    printf_highlight("\033[95m", "      ░              ░      ░           ░       ░     ░ ░        ░  \n");
    printf_highlight("\033[95m", "                                                                    \n");
}


// 2K1000 专属 main：最小闭环（串口/中断/内存/RAMDisk/用户进程）
void main_2k1000(void) {
    // 极早期直接输出，确认 C 入口
    extern void early_uart_puts(const char *);
    early_uart_puts("[EARLY] entered main_2k1000()\n");

    consoleinit();   // 若串口尚未 ready，这里会接管之后的 printf
    printfinit();
    printf("\n");
    print_springos_banner2();
    printf("\n");

    // 板内中断控制器 + EXTIOI
    apic_init();      // 在 LA2K1000 下路由到 iointc_2k1000_init()
    extioi_init();

    // 内存/进程/陷入框架
    kinit();          // 物理页分配器
    kvminit();        // 内核页表
    kvminithart();    // 开启分页
    procinit();
    futex_init();

    // Trap 初始化
    trapinit();

    // 文件系统：使用内置 RAMDisk（与 VF2 一致）
    vfs_ext4_init();
    ramdisk_init();

    // 创建第一个用户进程并进入调度
    userinit();
    scheduler();
}


