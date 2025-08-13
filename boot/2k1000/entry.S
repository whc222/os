#include "asm.h"

.section .head.text, "ax"
.global _entry
_entry:

        # 切换到自引用位置，确保后续 DMW 生效（参考 2k1000la）
        la.global   $t0, 0f
        jirl        $zero, $t0, 0
0:
        # DMW 配置（2k1000la 成功参数）：
        # DMWIN0: 0x9000_xxxx_xxxx_xxxx，Cacheable & IF 允许
        li.d        $t0, 0x9000000000000011
        csrwr       $t0, LOONGARCH_CSR_DMWIN0 
        # DMWIN1: 0x8000_xxxx_xxxx_xxxx，Uncached
        li.d        $t0, 0x8000000000000001
        csrwr       $t0, LOONGARCH_CSR_DMWIN1 
        li.d        $t0, 0x0000000000000000
        csrwr       $t0, LOONGARCH_CSR_DMWIN2
        csrwr       $t0, LOONGARCH_CSR_DMWIN3
        csrwr       $t0, LOONGARCH_CSR_TLBRENTRY 

        # 基本 CSR 初始化
        li.w        $t0, 0xb0             # PLV=0, IE=0, PG=1
        csrwr       $t0, LOONGARCH_CSR_CRMD
        invtlb      0x0, $zero, $zero
        li.w        $t0, 0x00
        csrwr       $t0, LOONGARCH_CSR_PRMD
        li.w        $t0, 0x00
        csrwr       $t0, LOONGARCH_CSR_EUEN

        # 设置每核栈
        la.global   $sp, boot_stack
        li.d        $a0, 1024*4
        csrrd       $a1, LOONGARCH_CSR_CPUID    # 获取CPUID
        addi.d      $tp, $a1, 0                 # tp = CPUID
        addi.d      $a1, $a1, 1                 # a1 = CPUID + 1
        mul.d       $a0, $a0, $a1               # a0 = 4096 * (CPUID + 1)
        add.d       $sp, $sp, $a0               # sp = boot_stack + 4096 * (CPUID + 1)

        # 极早期 UART 直接输出（纯汇编多基址探测，不依赖 C/$gp）
        # 直接盲写两组常见 UART 基址（均走 DMW1 0x8... 非缓存映射），逐字节输出 "EARLY OK\n"
        # 基址1：0x8000_1fe20000（2K1000LA 常用）
        li.d        $t1, 0x800000001fe20000
        # 输出序列
        ori         $t2, $zero, 69   # 'E'
        st.b        $t2, $t1, 0
        li.w        $t3, 0x2000; 0:
        addi.w      $t3, $t3, -1; bne $t3, $zero, 0b
        ori         $t2, $zero, 65   # 'A'
        st.b        $t2, $t1, 0
        li.w        $t3, 0x2000; 1:
        addi.w      $t3, $t3, -1; bne $t3, $zero, 1b
        ori         $t2, $zero, 82   # 'R'
        st.b        $t2, $t1, 0
        li.w        $t3, 0x2000; 2:
        addi.w      $t3, $t3, -1; bne $t3, $zero, 2b
        ori         $t2, $zero, 76   # 'L'
        st.b        $t2, $t1, 0
        li.w        $t3, 0x2000; 3:
        addi.w      $t3, $t3, -1; bne $t3, $zero, 3b
        ori         $t2, $zero, 89   # 'Y'
        st.b        $t2, $t1, 0
        li.w        $t3, 0x2000; 4:
        addi.w      $t3, $t3, -1; bne $t3, $zero, 4b
        ori         $t2, $zero, 32   # ' '
        st.b        $t2, $t1, 0
        li.w        $t3, 0x2000; 5:
        addi.w      $t3, $t3, -1; bne $t3, $zero, 5b
        ori         $t2, $zero, 79   # 'O'
        st.b        $t2, $t1, 0
        li.w        $t3, 0x2000; 6:
        addi.w      $t3, $t3, -1; bne $t3, $zero, 6b
        ori         $t2, $zero, 75   # 'K'
        st.b        $t2, $t1, 0
        li.w        $t3, 0x2000; 7:
        addi.w      $t3, $t3, -1; bne $t3, $zero, 7b
        ori         $t2, $zero, 10   # '\n'
        st.b        $t2, $t1, 0

        # 基址2：0x8000_1fe001e0（另一常见 UART0）
        li.d        $t1, 0x800000001fe001e0
        ori         $t2, $zero, 69;  st.b $t2, $t1, 0
        li.w        $t3, 0x2000; 8:  addi.w $t3, $t3, -1; bne $t3, $zero, 8b
        ori         $t2, $zero, 65;  st.b $t2, $t1, 0
        li.w        $t3, 0x2000; 9:  addi.w $t3, $t3, -1; bne $t3, $zero, 9b
        ori         $t2, $zero, 82;  st.b $t2, $t1, 0
        li.w        $t3, 0x2000; 10: addi.w $t3, $t3, -1; bne $t3, $zero, 10b
        ori         $t2, $zero, 76;  st.b $t2, $t1, 0
        li.w        $t3, 0x2000; 11: addi.w $t3, $t3, -1; bne $t3, $zero, 11b
        ori         $t2, $zero, 89;  st.b $t2, $t1, 0
        li.w        $t3, 0x2000; 12: addi.w $t3, $t3, -1; bne $t3, $zero, 12b
        ori         $t2, $zero, 32;  st.b $t2, $t1, 0
        li.w        $t3, 0x2000; 13: addi.w $t3, $t3, -1; bne $t3, $zero, 13b
        ori         $t2, $zero, 79;  st.b $t2, $t1, 0
        li.w        $t3, 0x2000; 14: addi.w $t3, $t3, -1; bne $t3, $zero, 14b
        ori         $t2, $zero, 75;  st.b $t2, $t1, 0
        li.w        $t3, 0x2000; 15: addi.w $t3, $t3, -1; bne $t3, $zero, 15b
        ori         $t2, $zero, 10;  st.b $t2, $t1, 0

        # 打印完毕后，继续进入内核 C 入口
        bl          main_2k1000

        # 跳转 2k1000 专属 main
        bl          main_2k1000

1:
        b           1b

    .section .bss.stack
    .align 12
    .globl boot_stack
boot_stack:
    .space 4096 * 4 * 4
    .globl boot_stack_top
boot_stack_top:

    .section .head.text, "ax"
    .globl early_uart_banner
early_uart_banner:
    la.global  $a0, banner_str
    bl         early_uart_puts
    jr         $ra

    .section .rodata
banner_str:
    .asciz "[EARLY] entered entry.S before main\n"

early_msg:
    .asciz "EARLY OK\n"


