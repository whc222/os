### LoongArch 2K1000 板子适配傻瓜式指导（按 VF2 上板顺序）

本手册面向 SpringOS 当前代码库，目标是把现有 LoongArch 内核快速移植到龙芯 2K1000LA 板子，整体“上板顺序/初始化阶段”严格参考 VF2 流程，但平台相关实现改为 2K1000。重点放在“需要新增哪些文件/目录、每个文件完整内容、要在现有文件里做哪些精确编辑与理由”。

主要参考：`loongson2K1000LA.md`（2K1000 用户手册）。文内引用寄存器/地址均来自该手册（尤其第 6/7/9/14/15 章）。

—— 如果你只想“直接上板跑起来”（使用内置 RAMDisk，不依赖外部存储/PCI），请完全照抄本手册第 1～4 节；若要启用 PCIe 存储/中断，请再执行第 5 节。

---

## 0. 总览与设计取舍

- 按 VF2 流程组织启动：entry → main → 内存/进程 → trap/中断 → 文件系统 → 第一个用户进程。
- 控制台/串口：沿用 16550 UART 驱动（`kernel/drive/uart.c`）。2K1000 的 UART 与 NS16550A 兼容（见手册 1.2.15、15 章），寄存器间距为 1 字节，地址位于 0x1fe0 APB 区域；出厂固件/BootROM 已配置好基础管脚复用与时钟，内核只需启用 FIFO/IRQ 即可。
- 中断：2K1000 内部 IO 中断控制器（下称 IOINTC）以及 EXTIOI/IOCSR 路由（见手册第 9 章、IOCSR 基址 0x1fe0_0000）。本内核在 LoongArch 路径已具备 `extioi.c` 支持，新增 2K1000 专用 `iointc` 初始化对齐手册的 INTx/EDGE/POLARITY/ROUTE。
- 存储：为“傻瓜式上板”，默认使用“内置 RAMDisk”方案，完全仿照 VF2：构建时将 `ramdisk.img` 链接为节，块设备层通过 `ramdisk_rw` 实现读写；后续如需 PCIe/SD/USB 存储，可在此基础上替换。
- 链接地址/DMW：复用现有 LA 入口与链接脚本（`boot/la/entry.S`、`kernel/la/kernel.ld`），DMW0/DMW1 已在入口设置；2K1000 Reset/Boot 逻辑由固件负责装载跳转。

---

## 1. 新增目录与文件（完整内容给出）

新增一个 2K1000 的板级头文件，集中放置板上外设基址与 IOINTC 地址；新增 IOINTC 初始化源文件；新增一个 Make 目标的占位链接脚本（直接复用 LA 的脚本，给出拷贝内容方便独立管理）。

需要新增：

- `include/board/` 目录
- `include/board/2k1000.h`
- `kernel/trap/la/iointc-2k1000.c`
- `kernel/2k1000/kernel.ld`

> 说明：之所以单独建 `include/board/`，是为了不污染通用 `memlayout.h`，并且把“可因板卡差异而变”的地址集中维护；`kernel/2k1000/kernel.ld` 目前与 `kernel/la/kernel.ld` 一致，便于后续调节装载地址而不影响通用 LA 流程。

### 1.1 新增 `include/board/2k1000.h`

用途：定义 2K1000 板上的 UART、IOINTC、IOCSR EXTIOI、PCIe ECAM 等关键基址/中断号，并作为选择性包含的板级配置头。

```c
#pragma once

#ifdef LOONGARCH

#include <stdint.h>

// ——— UART（兼容 NS16550A）
// 2K1000 手册 14/15 章：UART 为 APB 设备挂载在 0x1fe0_xxxx 区域。
// 常见出厂映射 UART0 在 0x1fe001e0（与 QEMU/LA 环境一致）。
#ifndef LA2K1000_UART0_BASE
#define LA2K1000_UART0_BASE 0x1fe001e0UL
#endif

// 板上 UART0 中断线号（IOINTC 索引）。通常为 2（参考现有内核与手册范例）。
#ifndef LA2K1000_UART0_IRQ
#define LA2K1000_UART0_IRQ 2
#endif

// ——— IOCSR EXTIOI（路由/屏蔽在 IOCSR，见手册 IOCSR 表）
#define LA2K1000_IOCSR_EXTIOI_EN_BASE      0x1600
#define LA2K1000_IOCSR_EXTIOI_ISR_BASE     0x1800
#define LA2K1000_IOCSR_EXTIOI_MAP_BASE     0x14c0
#define LA2K1000_IOCSR_EXTIOI_ROUTE_BASE   0x1c00
#define LA2K1000_IOCSR_EXRIOI_NODETYPE_BASE 0x14a0

// ——— IOINTC（2K1000 芯片级 IO 中断控制器，手册 9 章 0x1fe014xx）
#define LA2K1000_IOINTC_BASE        0x1fe01400UL
#define LA2K1000_INTISR_0           (LA2K1000_IOINTC_BASE + 0x20)  // 低 32 位状态
#define LA2K1000_INTIEN_0           (LA2K1000_IOINTC_BASE + 0x24)  // 低 32 位使能状态
#define LA2K1000_INTSI_0            (LA2K1000_IOINTC_BASE + 0x28)  // 低 32 位设置使能
#define LA2K1000_INTCLR_0           (LA2K1000_IOINTC_BASE + 0x2c)  // 低 32 位清除/脉冲清除
#define LA2K1000_INTPOL_0           (LA2K1000_IOINTC_BASE + 0x30)  // 低 32 位极性（0高有效/1低有效）
#define LA2K1000_INTEDGE_0          (LA2K1000_IOINTC_BASE + 0x34)  // 低 32 触发（1 脉冲/0 电平）

#define LA2K1000_ENTRY32_0          (LA2K1000_IOINTC_BASE + 0x40)  // 8×4B，为 0..31 路由
#define LA2K1000_ENTRY32_1          (LA2K1000_IOINTC_BASE + 0x44)  // 32..39
#define LA2K1000_ENTRY32_2          (LA2K1000_IOINTC_BASE + 0x48)  // 40..47
#define LA2K1000_ENTRY32_3          (LA2K1000_IOINTC_BASE + 0x4c)  // 48..55
#define LA2K1000_ENTRY32_4          (LA2K1000_IOINTC_BASE + 0x50)  // 56..63

#define LA2K1000_INTISR_1           (LA2K1000_IOINTC_BASE + 0x60)  // 高 32 位状态
#define LA2K1000_INTIEN_1           (LA2K1000_IOINTC_BASE + 0x64)
#define LA2K1000_INTSI_1            (LA2K1000_IOINTC_BASE + 0x68)
#define LA2K1000_INTCLR_1           (LA2K1000_IOINTC_BASE + 0x6c)
#define LA2K1000_INTPOL_1           (LA2K1000_IOINTC_BASE + 0x70)
#define LA2K1000_INTEDGE_1          (LA2K1000_IOINTC_BASE + 0x74)

// 统一几个常用外设的 IRQ 索引（与当前代码习惯保持一致）
#ifndef LA2K1000_PCIE_IRQ
#define LA2K1000_PCIE_IRQ 32
#endif

// 可选：ECAM/IO 内存窗口（若后续启用 PCIe，可参考固件窗口设置）
#define LA2K1000_PCIE0_ECAM   0x20000000UL   // 由固件映射
#define LA2K1000_PCIE0_MMIO   0x40000000UL   // 由固件映射

#endif // LOONGARCH
```

### 1.2 新增 `kernel/trap/la/iointc-2k1000.c`

用途：初始化 2K1000 的 IO 中断控制器（不是 LS7A 的寄存器），设置：

- 使能 UART0/PCIe 中断，
- 设置触发类型（根据手册 9.1：大多数为电平触发，DMA/MSI 为脉冲触发），
- 路由到核 0 的外部中断脚（EXTIOI 再送达 CPU），
- 提供 acknowledge/clear 的封装供 `trap/la/trap.c` 使用（实际清除行为依然通过 EXTIOI 的 ISR 写 1 清除）。

```c
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "extioi.h"
#include "board/2k1000.h"

static inline void writel(uint32 val, uint64 addr) {
  *(volatile uint32*)(addr) = val;
}
static inline uint32 readl(uint64 addr) {
  return *(volatile uint32*)(addr);
}

// 将中断按电平触发/极性默认配置，并使能常用外设中断。
// 路由：全部路由到 CPU0（核 0）的 EXTIOI 入口。
void iointc_2k1000_init(void) {
  // 1) 默认极性为 0（高有效），常见有源低可按板级实际调整；
  writel(0x00000000u, LA2K1000_INTPOL_0);
  writel(0x00000000u, LA2K1000_INTPOL_1);

  // 2) 触发方式：大多数为电平；DMA/MSI 为脉冲。这里先将 UART0 置电平，PCIe 置脉冲更稳健。
  uint32 edge0 = readl(LA2K1000_INTEDGE_0);
  // 清 UART0（电平触发）
  edge0 &= ~(1u << LA2K1000_UART0_IRQ);
  // 置 PCIe（脉冲触发）
  edge0 |= (1u << LA2K1000_PCIE_IRQ);
  writel(edge0, LA2K1000_INTEDGE_0);

  // 3) 路由（ENTRY）：每 8bit 表示一路的路由 CPU 号，此处全部路由到 CPU0。
  // 低 32（0..31）
  writel(0x00000000u, LA2K1000_ENTRY32_0);
  // 32..63
  writel(0x00000000u, LA2K1000_ENTRY32_1);
  writel(0x00000000u, LA2K1000_ENTRY32_2);
  writel(0x00000000u, LA2K1000_ENTRY32_3);
  writel(0x00000000u, LA2K1000_ENTRY32_4);

  // 4) 清状态
  writel((1u << LA2K1000_UART0_IRQ) | (1u << LA2K1000_PCIE_IRQ), LA2K1000_INTCLR_0);

  // 5) 使能 UART0/PCIe
  writel((1u << LA2K1000_UART0_IRQ) | (1u << LA2K1000_PCIE_IRQ), LA2K1000_INTSI_0);
}

// 可选：查询/调试 IOINTC 原始 pending（EXTIOI 前）。
uint64 iointc_2k1000_pending(void) {
  uint64 hi = (uint64)readl(LA2K1000_INTISR_1);
  uint64 lo = (uint64)readl(LA2K1000_INTISR_0);
  return (hi << 32) | lo;
}
```

### 1.3 新增 `kernel/2k1000/kernel.ld`

用途：给 2K1000 独立的链接脚本入口，先与 `kernel/la/kernel.ld` 保持一致（便于后续按板卡固件要求调整起始地址）。

```ld
OUTPUT_ARCH( "loongarch" )
ENTRY( _entry )

SECTIONS
{
  . = 0x9000000080000000;

  kernel_start = .;

  . = ALIGN(4K);

  .text : {
    *(.text .text.*)
    . = ALIGN(0x1000);
    _keentry = .;
    *(k_eentry)
    . = ALIGN(0x1000);
    _ueentry = .;
    *(u_eentry)
    . = ALIGN(0x1000);
    _tlbrentry = .;
    *(tlbrentry)
    . = ALIGN(0x1000);
    _merrentry = .;
    *(merrentry)
    . = ALIGN(0x1000);
    _sig_trampoline = .;
    *(sigtrampsec)
    . = ALIGN(0x1000);
    ASSERT(. - _sig_trampoline == 0x1000, "error: signal trampoline larger than one page");
    PROVIDE(etext = .);
  }

    . = ALIGN(4K);

    .rodata : {
        srodata = .;
        *(.rodata .rodata.*)
        erodata = .;
    }

    . = ALIGN(4K);

    .data : {
        sdata = .;
        *(.data .data.*)
        edata = .;
    }

    . = ALIGN(4K);
    bss_start = .;
    .bss : {
        *(.bss.stack)
        sbss_clear = .;
        *(.sbss .bss .bss.*)
        ebss_clear = .;
    }
    bss_end = .;

    . = ALIGN(8);
    PROVIDE(end = .);
}
```

---

## 1.4 新增 `boot/2k1000/` 目录与完整启动代码

为避免与通用 LoongArch 路径耦合，按板卡拆分独立入口与 main：

- `boot/2k1000/entry.S`
- `boot/2k1000/main-2k1000.c`

两者完整内容如下。

#### 1.4.1 `boot/2k1000/entry.S`

```asm
#include "asm.h"

.section .text
.global _entry
_entry:

        # DMW 配置（与现有 loongarch 入口一致）
        li.d        $t0, 0x8000000000000001
        csrwr       $t0, LOONGARCH_CSR_DMWIN0
        li.d        $t0, (0x9000000000000001 | 1 << 4)
        csrwr       $t0, LOONGARCH_CSR_DMWIN1
        csrwr       $t0, LOONGARCH_CSR_TLBRENTRY

        # 基本 CSR 初始化
        li.w        $t0, 0xb0
        csrwr       $t0, LOONGARCH_CSR_CRMD
        li.w        $t0, 0x00
        csrwr       $t0, LOONGARCH_CSR_PRMD
        li.w        $t0, 0x00
        csrwr       $t0, LOONGARCH_CSR_EUEN

        # 设置每核栈
        la.global   $sp, boot_stack
        li.d        $a0, 1024*4
        csrrd       $a1, LOONGARCH_CSR_CPUID    # 获取 CPUID
        addi.d      $tp, $a1, 0                 # tp = CPUID
        addi.d      $a1, $a1, 1                 # a1 = CPUID + 1
        mul.d       $a0, $a0, $a1               # a0 = 4096 * (CPUID + 1)
        add.d       $sp, $sp, $a0               # sp = boot_stack + 4096*(CPUID+1)

        # 跳转到 2k1000 专属 main
        bl          main_2k1000

1:      b           1b

    .section .bss.stack
    .align 12
    .globl boot_stack
boot_stack:
    .space 4096 * 4 * 4
    .globl boot_stack_top
boot_stack_top:
```

> 说明：与 `boot/la/entry.S` 一致的 DMW/CSR 初始化；仅将 C 入口改为 `main_2k1000`。

#### 1.4.2 `boot/2k1000/main-2k1000.c`

```c
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "defs.h"
#include "fs/vfs/file.h"
#include "fs/vfs/fs.h"
#include "fs/vfs/inode.h"
#include "fs/vfs_ext4_ext.h"

extern void print_springos_banner2(void);

// 2K1000 专属 main：最小闭环（串口/中断/内存/RAMDisk/用户进程）
void main_2k1000(void) {
    consoleinit();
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
```

> 说明：
> - 流程与 `boot/main.c` 的 LoongArch 分支一致，但改为固定 RAMDisk 方案，且不依赖 `virtio_*`；
> - `apic_init()` 在 `LA2K1000` 下即调用 `iointc_2k1000_init()`（见第 2.3 节编辑）。

---

## 2. 现有文件的“最小必要编辑”（按 VF2 顺序排列）

本段所有编辑均可通过“条件编译宏 LA2K1000”来隔离，不影响 QEMU/LA 虚拟机和 VF2 流程。

### 2.1 `Makefile`：新增 2K1000 目标与 RAMDisk 构建

在工具链/CFLAGS 区段后追加：

```diff
@@
 # LoongArch specific CFLAGS
 CFLAGS_LA += -D LOONGARCH
@@
+# 2K1000 specific CFLAGS
+CFLAGS_LA2K1000 = $(CFLAGS_COMMON)
+CFLAGS_LA2K1000 += -D LOONGARCH -D LA2K1000
+CFLAGS_LA2K1000 += -static -nostartfiles -fno-pic
+CFLAGS_LA2K1000 += -Wno-shift-overflow

@@
 # LoongArch specific objects
 OBJS_LA = \
   boot/la/entry.o \
   boot/main-la.o \
   boot/la/initcode.o \
   $(K_SRC_COMMON:.c=-la.o) \
   $(K_ASM_COMMON:.S=-la.o) \
   $(K_SRC_LA:.c=-la.o) \
   $(K_ASM_LA:.S=-la.o)

+# 2K1000 specific objects（独立 boot/2k1000，严格参考 VF2 的组织）
+OBJS_LA2K1000 = \
+  boot/2k1000/entry.o \
+  boot/2k1000/main-2k1000.o \
+  boot/la/initcode.o \
+  kernel/trap/la/iointc-2k1000.o \
+  $(K_SRC_COMMON:.c=-la2k1000.o) \
+  $(K_ASM_COMMON:.S=-la2k1000.o) \
+  $(K_SRC_LA:.c=-la2k1000.o) \
+  $(K_ASM_LA:.S=-la2k1000.o)

@@
 # === VF2 构建目标 ===
@@
 all: kernel-rv kernel-la

+# === 2K1000 构建目标（内置 RAMDisk 上板）===
+ramdisk-2k1000.img: $(UPROGS_LA) tools/create_ramdisk.sh
+	@echo "=== Creating RAMDisk for 2K1000 ==="
+	@$(MAKE) $(UPROGS_LA)
+	@./tools/create_ramdisk.sh loongarch-2k1000
+
+kernel-la2k1000: $U/initcode-la $(OBJS_LA2K1000) $K/2k1000/kernel.ld ramdisk-2k1000.img
+	@echo "=== Building 2K1000 kernel (with RAMDisk) ==="
+	$(OBJCOPY_LA) -I binary -O elf64-loongarch -B loongarch \
+	  --rename-section .data=.ramdisk,alloc,load,readonly,data,contents \
+	  --set-section-alignment .ramdisk=4096 \
+	  ramdisk-2k1000.img ramdisk-2k1000.o
+	$(LD_LA) -r -o ramdisk-embed-2k1000.o ramdisk-2k1000.o
+	$(LD_LA) $(LDFLAGS_LA) -T $K/2k1000/kernel.ld -o kernel-la2k1000 $(OBJS_LA2K1000) ramdisk-embed-2k1000.o
+	$(OBJDUMP_LA) -S kernel-la2k1000 > kernel-la2k1000.asm
+	$(OBJDUMP_LA) -t kernel-la2k1000 | sed '1,/SYMBOL TABLE/d; s/ .* / /; /^$$/d' > kernel-la2k1000.sym
+	$(OBJCOPY_LA) -O binary kernel-la2k1000 kernel-la2k1000.bin
+	@echo "=== 2K1000 kernel build completed ==="
+	@echo "Kernel binary: kernel-la2k1000.bin"
+	@ls -lh kernel-la2k1000.bin

+# 2K1000 通用编译规则（严格仿 VF2 的 -vf2.o 规则）
 %-la2k1000.o: %.c
 	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<
 %-la2k1000.o: %.S
 	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

+# 专项规则：避免 boot/2k1000/ 被其他模式误编译
+boot/2k1000/entry.o: boot/2k1000/entry.S
+	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<
+boot/2k1000/main-2k1000.o: boot/2k1000/main-2k1000.c
+	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<
```

理由：
- 单独的 `CFLAGS_LA2K1000` 与 `OBJS_LA2K1000` 避免影响现有 `kernel-la`；
- 构建 `ramdisk-2k1000.img` 并以节的方式嵌入（与 VF2 同理）；
- 生成 `kernel-la2k1000.bin` 作为最终上板镜像。

### 2.2 `include/memlayout.h`：为 2K1000 切换 UART/IRQ/物理地址宏

在 `#elif defined(LOONGARCH)` 分支内，加入对 `LA2K1000` 的分支优先级判断，避免覆盖通用 LA：

```diff
@@
#elif defined(LOONGARCH)

+#ifdef LA2K1000
+#include "board/2k1000.h"
+#define UART0      (LA2K1000_UART0_BASE | DMWIN_MASK)
+#define UART0_IRQ  LA2K1000_UART0_IRQ
+#define CLOCK_IRQ  5
+#define PHYSBASE   (0x90000000UL | DMWIN_MASK)
+#define PHYSTOP    (PHYSBASE + 512 * 1024 * 1024)
+#define TRAPFRAME  (MAXVA - PGSIZE)
+#define SIG_TRAMPOLINE (TRAPFRAME - PGSIZE)
+#define MMAPEND    SIG_TRAMPOLINE
+#define PA2VA(pa)  ((pa) & (~(DMWIN_MASK)))
+#else
 // 现有 LOONGARCH 默认（QEMU/LS7A）保持不变
 #define DMWIN_MASK 0x9000000000000000
 #define DMWIN1_MASK 0x8000000000000000
@@
 #define MMAPEND SIG_TRAMPOLINE
 #define PA2VA(pa) ((pa) & (~(DMWIN_MASK)))
+#endif // LA2K1000
```

理由：
- 2K1000 下 UART0、IOINTC 的物理区域位于 0x1fe0_xxxx；通过 DMW 映射后内核以直映访问；
- 其余内存布局保持与现有 LA 一致，避免牵动更大范围改动。

### 2.3 `kernel/trap/la/apic.c`：改为调用 2K1000 IOINTC 初始化

保留原 LS7A 版本，用 `#ifdef LA2K1000` 分支切换到新文件提供的初始化函数：

```diff
@@
 void apic_init(void) {
-    *(volatile uint64*)(LS7A_INT_MASK_REG) = ~((0x1UL << UART0_IRQ) | (0x1UL << PCIE_IRQ));
-    *(volatile uint64*)(LS7A_INT_EDGE_REG) = (0x1UL << UART0_IRQ) | (0x1UL << PCIE_IRQ);
-    *(volatile uint8*)(LS7A_INT_HTMSI_VEC_REG + UART0_IRQ) = UART0_IRQ;
-    *(volatile uint8*)(LS7A_INT_HTMSI_VEC_REG + PCIE_IRQ) = PCIE_IRQ;
-    *(volatile uint64*)(LS7A_INT_POL_REG) = 0x0UL;
+#ifdef LA2K1000
+    extern void iointc_2k1000_init(void);
+    iointc_2k1000_init();
+#else
+    *(volatile uint64*)(LS7A_INT_MASK_REG) = ~((0x1UL << UART0_IRQ) | (0x1UL << PCIE_IRQ));
+    *(volatile uint64*)(LS7A_INT_EDGE_REG) = (0x1UL << UART0_IRQ) | (0x1UL << PCIE_IRQ);
+    *(volatile uint8*)(LS7A_INT_HTMSI_VEC_REG + UART0_IRQ) = UART0_IRQ;
+    *(volatile uint8*)(LS7A_INT_HTMSI_VEC_REG + PCIE_IRQ) = PCIE_IRQ;
+    *(volatile uint64*)(LS7A_INT_POL_REG) = 0x0UL;
+#endif
 }
```

理由：
- LS7A 与 2K1000 的外设中断控制寄存器地址不同（LS7A：0x1000_0000 开始；2K1000：0x1fe0_1400 开始），分支处理最稳定。

### 2.4 `kernel/trap/la/extioi.c`：无需改动，补充路由含义

现有实现已使用 IOCSR（`0x1600`/`0x1800`/`0x1c00`），与 2K1000 一致。仅建议在注释里标注“与 2K1000 IOCSR 对齐”，无需代码改动。

### 2.5 `kernel/drive/uart.c`：无需改动

2K1000 的 UART 与 NS16550A 兼容，寄存器步长为 1；当前代码使用 `#ifdef VF2` 切 4 字节步长，其余平台默认 1 字节，直接复用。

### 2.6 `kernel/fs/ramdisk.c` 与 `kernel/fs/bio.c`：让 2K1000 复用 VF2 的 RAMDisk 路径

修改两处条件编译，使 2K1000 与 VF2 共享 `ramdisk_rw` 实现：

```diff
--- a/kernel/fs/ramdisk.c
+++ b/kernel/fs/ramdisk.c
@@
-#ifdef VF2
+#if defined(VF2) || defined(LA2K1000)
   // ramdisk that uses embedded filesystem image
   // ... 保持文件其余内容不变 ...
 #endif

--- a/kernel/fs/bio.c
+++ b/kernel/fs/bio.c
@@
-#ifdef VF2
+#if defined(VF2) || defined(LA2K1000)
   void ramdisk_rw(struct buf *b, int write);
 #endif
@@
-#ifdef VF2
+#if defined(VF2) || defined(LA2K1000)
   ramdisk_rw(b, 0);  // 0 = read
 #else
@@
-#ifdef VF2
+#if defined(VF2) || defined(LA2K1000)
   ramdisk_rw(b, 1);  // 1 = write
 #else
```

理由：
- 与 VF2 一样，先以内置 RAMDisk 保证“开机有根文件系统”；后续再切换 SD/PCIe/USB 时仅需恢复这一条件编译。

### 2.7 `boot/main.c`（LOONGARCH 分支）：插入 IOINTC/EXTIOI 初始化顺序，并在 2K1000 下启用 RAMDisk

在 `#elif defined(LOONGARCH)` 分支中：

```diff
@@
-        virtio_probe();
-
-        apic_init();    // set up LS7A1000 interrupt controller
-        extioi_init();  // extended I/O interrupt controller
+        // 2K1000：若启用 LA2K1000，先初始化板内 IOINTC，再初始化 EXTIOI
+        // 其他 LoongArch 平台维持原有顺序
#ifdef LA2K1000
        apic_init();    // 实际调用 iointc_2k1000_init()
        extioi_init();
#else
        virtio_probe();
        apic_init();
        extioi_init();
#endif
@@
-        vfs_ext4_init();     // 初始化lwext4
-        virtio_disk_init();  // emulated hard disk
+        vfs_ext4_init();
#ifdef LA2K1000
        extern void ramdisk_init(void);
        ramdisk_init();      // 与 VF2 一致：使用内置 RAMDisk
#else
        virtio_disk_init();
#endif
```

理由：
- 2K1000 的最小可运行闭环选择 RAMDisk，不依赖外部设备；
- 中断初始化顺序与手册建议一致：先板内中断控制器（IOINTC），再 EXTIOI 路由。

---

## 3. 启动/调试要点（与 VF2 一致的时序）

按 VF2 流程核对“上电到用户态”的关键里程碑：

1) `boot/la/entry.S`：
- 设置 DMWIN0/1，屏蔽/初始化 CRMD/PRMD/EUEN，设置栈，跳转 `main`。
- 该文件已适配 LoongArch，不需要 2K1000 特改。

2) `boot/main.c`（LoongArch 分支）：
- `consoleinit()` / `printfinit()` → 串口即可输出；若无输出，核对 `UART0` 基址与管脚复用（手册 2.4、5.3、15 章）。
- `apic_init()` → 2K1000 下即 `iointc_2k1000_init()`；`extioi_init()` → 使能与路由到 CPU0。
- `trapinit()` / `trapinithart()` → 时间中断与外部中断框架建立；
- `vfs_ext4_init()` + `ramdisk_init()` → `bio.c` 读取来自内置镜像数据；
- `userinit()` → 第一个用户进程。

3) `kernel/trap/la/trap.c`：
- 外部中断路径：`extioi_claim()` → 命中 `UART0_IRQ` 则 `uartintr()`；命中 `PCIE_IRQ` 可接入后续存储/网卡；处理后经 `extioi_complete()` 清除。
- 定时中断：`TI_VEC` 清 `TICLR`（`w_csr_ticlr(CSR_TICLR_CLR)`）。

4) `kernel/drive/uart.c`：
- 若收不到中断，先用 `uartputc_sync()` 验证 TX；再检查 `IER_RX_ENABLE` 是否打开；必要时读取 `LSR`/`RHR` 保证 FIFO 清空。

5) RAMDisk：
- 若挂载失败，开启 `ramdisk.c` 中调试打印，确认链接时嵌入节 `.ramdisk` 是否存在（查看 `kernel-la2k1000.asm`）。

---

## 4. 一键构建与产物

```bash
# 生成 2K1000 内置 RAMDisk 内核
make kernel-la2k1000 | cat

# 产物：
# - kernel-la2k1000        （ELF）
# - kernel-la2k1000.bin    （二进制镜像，上板常用）
# - kernel-la2k1000.asm/sym（调试用）
```

上板方式依实际 BootLoader 而定（SPI/U-Boot/板载 Loader）。若使用 U-Boot，可通过串口或网口 `loadb/tftpboot` 后 `go` 到镜像入口；入口地址与链接脚本保持一致。

---

## 5. （可选）开启 PCIe/virtio/中断高级特性

当需要替换 RAMDisk 为实际块设备时：

- `include/dev/pci/pci.h` 中的 ECAM/MMIO 与 `PCIE_IRQ` 已有定义；确保 `virtio_probe()` 生效（见 `boot/main.c` 的非 `LA2K1000` 分支），或在 `LA2K1000` 下自行调用；
- 依据手册 9.1/9.5，将 `LA2K1000_INTEDGE_*` 相应位设置为“脉冲触发”，并在 `iointc-2k1000.c` 中为设备 BAR/MSI-X 完成路由；
- 根据手册 6.3.11 的 PCIE 配置头映射（0xFE_0000_4800 起），或固件提供的 ECAM 窗口，校准 `pci_config_*` 读写基址（必要时与固件/BIOS 工程对齐）。

建议先在串口与定时中断完全稳定后，再切换 PCIe 存储，分步验证。

---

## 6. 关键差异点与常见坑（对照手册条目）

- 串口管脚复用：手册 2.4、表 2-22、“uart*_sel”；需要确保固件将 DVO0/LIO/UART 复用开关正确指向 UART 通道，否则 UART 无波形。
- 中断触发类型：手册 9.1 明确 DMA/PCIe MSI 为脉冲触发，其余多为电平；若全部设为电平可能导致“只触发一次”。
- 路由寄存器 ENTRYxx：每 8bit 一个中断路由 CPU 号，手册 9.3/9.4；若路由错误将出现 pending 不达 CPU。
- IOCSR EXTIOI：`EN/MAP/ROUTE/ISR` 的写法务必写 64 位宽（本内核已封装 `iocsr_writeq`/`iocsr_readq`）。
- DMW 映射：入口已开启 DMW0/1，访问 `0x1fe0_xxxx` 需要在直映窗口内；若固件改变窗口，需同步入口。

---

## 7. 变更小结（面向代码审查）

- 新增：`include/board/2k1000.h`、`kernel/trap/la/iointc-2k1000.c`、`kernel/2k1000/kernel.ld`。
- Make：新增 `kernel-la2k1000` 目标与 `-la2k1000.o` 规则，内置 `ramdisk-2k1000.img`。
- 条件编译：`LA2K1000` 控制 `memlayout.h`/RAMDisk/IOINTC 路径。
- 保持：`boot/la/entry.S`、`kernel/la/kernel.ld`、`extioi.c`、`uart.c` 原样复用。

完成以上步骤后，串口输出、定时中断、RAMDisk 文件系统应可在 2K1000 板上以与 VF2 近似的流程跑通。

---

## 2.8 `include/memlayout.h`：补足 `LA2K1000` 块，使其“像 VF2 一样完整”

为避免宏顺序问题，建议在 `#elif defined(LOONGARCH)` 分支内按以下顺序组织：先放 DMW 宏，再进入 `#ifdef LA2K1000`，确保对 `UART0` 虚拟映射可直接 OR 掉 `DMWIN_MASK`。

推荐编辑（精确位置：`#elif defined(LOONGARCH)` 分支开头附近）：

```diff
@@
 #elif defined(LOONGARCH)
-// Physical memory layout（原有内容）
+// Physical memory layout（LoongArch）

+// LoongArch 直映窗口（与现有一致）
+#define DMWIN_MASK  0x9000000000000000
+#define DMWIN1_MASK 0x8000000000000000
+#define VIRT_DMWIN_MASK 0xf000000000000000
+
+#define VIRT2PHY(addr) ((addr) & ~VIRT_DMWIN_MASK)

+#ifdef LA2K1000
+// 2K1000 板级映射（与 VF2 块相同的“完整度”）：UART/IRQ/物理内存/栈布局
+#include "board/2k1000.h"
+
+// UART 与中断编号（IOINTC 提供 UART0=2，定时器仍用 5）
+#define UART0     (LA2K1000_UART0_BASE | DMWIN_MASK)
+#define UART0_IRQ LA2K1000_UART0_IRQ
+#define CLOCK_IRQ 5

+// 用户物理内存直映区（与现有 LoongArch 约定保持一致）
+#define PHYSBASE (0x90000000UL | DMWIN_MASK)
+#define PHYSTOP  (PHYSBASE + 512 * 1024 * 1024)

+// 内核/用户栈与陷阱帧布局（对齐 VF2 的表达完整度）
+#define USTACK_PAGE 32
+#define USTACK       (MAXVA - 512 * 10 * PGSIZE - USTACK_PAGE * PGSIZE)
+#define USTACK_GURAD_PAGE (USTACK - PGSIZE)
+#define USTACK_TOP   (USTACK + USTACK_PAGE * PGSIZE)

+#define TRAPFRAME    (MAXVA - PGSIZE)
+#define SIG_TRAMPOLINE (TRAPFRAME - PGSIZE)
+#define MMAPEND      SIG_TRAMPOLINE

+// 每进程内核栈布局（延续现有 LoongArch 定义方式）
+#define KSTACK(p) (TRAPFRAME - ((p) + 1) * 2 * PGSIZE)

+// 便捷宏
+#define PA2VA(pa) ((pa) & (~(DMWIN_MASK)))

+#else
 // 现有 LoongArch 默认（QEMU/LS7A）保持不变
-#define DMWIN_MASK 0x9000000000000000
-#define DMWIN1_MASK 0x8000000000000000
-#define VIRT_DMWIN_MASK 0xf000000000000000
-
-#define VIRT2PHY(addr) ((addr) & ~VIRT_DMWIN_MASK)
@@
 #define MMAPEND SIG_TRAMPOLINE
 #define PA2VA(pa) ((pa) & (~(DMWIN_MASK)))
+#endif // LA2K1000
```

要点：
- 显式把 `DMWIN_MASK` 等直映宏前置，避免 `UART0` 定义依赖顺序问题；
- 按 VF2 的“完整度”写齐用户栈、TRAPFRAME、SIG_TRAMPOLINE 等宏，便于统一心智模型；
- 不在此文件定义 IOINTC/EXTIOI 寄存器（它们属于板级/中断控制器实现，保留在 `board/2k1000.h` 与 `trap/la` 内）。

---

## 2.9 `Makefile`：对标 VF2 细化规则，切换至 `boot/2k1000/`

将先前的 `OBJS_LA2K1000` 从 `boot/la` 切到 `boot/2k1000`，同时复用 VF2 的“内置 RAMDisk 嵌入式链接”方式。

```diff
@@
-# 2K1000 specific objects（沿用 LA 流程，额外加入 IOINTC 与 RAMDisk）
-OBJS_LA2K1000 = \
-  boot/la/entry.o \
-  boot/main-la.o \
-  boot/la/initcode.o \
-  kernel/trap/la/iointc-2k1000.o \
-  $(K_SRC_COMMON:.c=-la2k1000.o) \
-  $(K_ASM_COMMON:.S=-la2k1000.o) \
-  $(K_SRC_LA:.c=-la2k1000.o) \
-  $(K_ASM_LA:.S=-la2k1000.o)
+# 2K1000 specific objects（独立 boot/2k1000，严格参考 VF2 的组织）
+OBJS_LA2K1000 = \
+  boot/2k1000/entry.o \
+  boot/2k1000/main-2k1000.o \
+  boot/la/initcode.o \
+  kernel/trap/la/iointc-2k1000.o \
+  $(K_SRC_COMMON:.c=-la2k1000.o) \
+  $(K_ASM_COMMON:.S=-la2k1000.o) \
+  $(K_SRC_LA:.c=-la2k1000.o) \
+  $(K_ASM_LA:.S=-la2k1000.o)
@@
-ramdisk-2k1000.img: $(UPROGS_LA) tools/create_ramdisk.sh
+ramdisk-2k1000.img: $(UPROGS_LA) tools/create_ramdisk.sh
 	@echo "=== Creating RAMDisk for 2K1000 ==="
 	@$(MAKE) $(UPROGS_LA)
 	@./tools/create_ramdisk.sh loongarch-2k1000
@@
-kernel-la2k1000: $U/initcode-la $(OBJS_LA2K1000) $K/2k1000/kernel.ld ramdisk-2k1000.img
+kernel-la2k1000: $U/initcode-la $(OBJS_LA2K1000) $K/2k1000/kernel.ld ramdisk-2k1000.img
 	@echo "=== Building 2K1000 kernel (with RAMDisk) ==="
 	$(OBJCOPY_LA) -I binary -O elf64-loongarch -B loongarch \
 	  --rename-section .data=.ramdisk,alloc,load,readonly,data,contents \
 	  --set-section-alignment .ramdisk=4096 \
 	  ramdisk-2k1000.img ramdisk-2k1000.o
 	$(LD_LA) -r -o ramdisk-embed-2k1000.o ramdisk-2k1000.o
 	$(LD_LA) $(LDFLAGS_LA) -T $K/2k1000/kernel.ld -o kernel-la2k1000 $(OBJS_LA2K1000) ramdisk-embed-2k1000.o
 	$(OBJDUMP_LA) -S kernel-la2k1000 > kernel-la2k1000.asm
 	$(OBJDUMP_LA) -t kernel-la2k1000 | sed '1,/SYMBOL TABLE/d; s/ .* / /; /^$$/d' > kernel-la2k1000.sym
 	$(OBJCOPY_LA) -O binary kernel-la2k1000 kernel-la2k1000.bin
 	@echo "=== 2K1000 kernel build completed ==="
 	@echo "Kernel binary: kernel-la2k1000.bin"
 	@ls -lh kernel-la2k1000.bin

+# 2K1000 通用编译规则（严格仿 VF2 的 -vf2.o 规则）
 %-la2k1000.o: %.c
 	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<
 %-la2k1000.o: %.S
 	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<

+# 专项规则：避免 boot/2k1000/ 被其他模式误编译
+boot/2k1000/entry.o: boot/2k1000/entry.S
+	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<
+boot/2k1000/main-2k1000.o: boot/2k1000/main-2k1000.c
+	$(CC_LA) $(CFLAGS_LA2K1000) -c -o $@ $<
```

若 `-I` 需要补充板级目录，可在 `CFLAGS_LA2K1000` 追加：`-I./include/board`。

---

## 2.10 与 `loongarch/` 目录的边界说明

仓库中的 `loongarch/` 目录是 Linux 内核 LoongArch 架构移植的参考代码，并非本教学 OS 的直接来源。本文档所有“新增/修改”均在 `boot/`、`kernel/`、`include/` 这套教学 OS 树内完成，不依赖 `loongarch/` 目录内容。请勿混用两套工程的头文件/寄存器符号，以免出现编译/链接冲突。

---

## 2.11 汇总：本次补充的关键点

- 新增 `boot/2k1000/entry.S` 与 `boot/2k1000/main-2k1000.c` 的完整可用代码。
- `memlayout.h` 的 `LA2K1000` 块显式前置 DMW 宏，并补齐用户栈/陷阱帧等宏，做到与 VF2 块等价的“完整度”。
- `Makefile` 的 2K1000 目标严格参考 VF2：独立 boot 入口、二段式内置 RAMDisk 嵌入、专用编译规则，产物为 `kernel-la2k1000.bin`。
