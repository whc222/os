# HAL 硬件抽象层实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 为 xv6 构建中等粒度 HAL，支持 LoongArch 和 RISC-V 双平台，消除 `platform.h` 的 `#ifdef` 分支，统一块设备、串口、中断控制器驱动接口。

**Architecture:** CPU 核心用 `static inline`（编译期选择），块设备/UART/中断控制器用 ops 表（运行期注册）。新代码在 `include/hal/` 和 `kernel/hal/`，逐步替换 `kernel/drive/` 旧代码。

**Tech Stack:** C (freestanding), LoongArch GCC, RISC-V GCC, xv6 kernel

**文件结构:**
```
include/hal/
  arch.h          — 平台选择，根据编译宏 include arch/la.h 或 arch/rv.h
  arch/la.h       — LA CPU 核心 inline 函数（从 platform.h 拆出）
  arch/rv.h       — RV CPU 核心 inline 函数（从 platform.h 拆出）
  blkdev.h        — 块设备 ops 接口 + 注册函数声明
  uart.h          — 串口 ops 接口 + 注册函数声明
  intr.h          — 中断控制器 ops 接口 + 注册函数声明

kernel/hal/
  common.c        — blkdev/uart/intr 全局注册表实现
  la/
    arch_init.c   — LA 平台初始化：注册 uart/blkdev/intr ops
    uart.c        — LA 串口驱动（阶段2）
    intr.c        — LA 中断控制器 extioi（阶段3）
    blkdev.c      — LA virtio-blk-pci 驱动（阶段3）
  rv/
    arch_init.c   — RV 平台初始化：注册 uart/blkdev/intr ops
    uart.c        — RV 串口驱动（阶段2）
    intr.c        — RV PLIC 中断控制器（阶段3）
    blkdev.c      — RV virtio-mmio 驱动（阶段3）
```

---
```

<｜｜DSML｜｜parameter name="content" string="true"># HAL 硬件抽象层实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 为 xv6 构建中等粒度 HAL，支持 LoongArch 和 RISC-V 双平台，消除 `platform.h` 的 `#ifdef` 分支，统一块设备、串口、中断控制器驱动接口。

**Architecture:** CPU 核心用 `static inline`（编译期选择），块设备/UART/中断控制器用 ops 表（运行期注册）。新代码在 `include/hal/` 和 `kernel/hal/`，逐步替换 `kernel/drive/` 旧代码。

**Tech Stack:** C (freestanding), LoongArch GCC, RISC-V GCC, xv6 kernel

**文件结构:**
```
include/hal/
  arch.h          — 平台选择，根据编译宏 include arch/la.h 或 arch/rv.h
  arch/la.h       — LA CPU 核心 inline 函数（从 platform.h 拆出）
  arch/rv.h       — RV CPU 核心 inline 函数（从 platform.h 拆出）
  blkdev.h        — 块设备 ops 接口 + 注册函数声明
  uart.h          — 串口 ops 接口 + 注册函数声明
  intr.h          — 中断控制器 ops 接口 + 注册函数声明

kernel/hal/
  common.c        — blkdev/uart/intr 全局注册表实现
  la/
    arch_init.c   — LA 平台初始化：注册 uart/blkdev/intr ops
    uart.c        — LA 串口驱动（阶段2）
    intr.c        — LA 中断控制器 extioi（阶段3）
    blkdev.c      — LA virtio-blk-pci 驱动（阶段3）
  rv/
    arch_init.c   — RV 平台初始化：注册 uart/blkdev/intr ops
    uart.c        — RV 串口驱动（阶段2）
    intr.c        — RV PLIC 中断控制器（阶段3）
    blkdev.c      — RV virtio-mmio 驱动（阶段3）
```

---

## 阶段 1：搭建 HAL 框架

### Task 1: 创建 HAL 目录结构和 CPU 核心头文件

**Files:**
- Create: `include/hal/arch.h`
- Create: `include/hal/arch/la.h`
- Create: `include/hal/arch/rv.h`

- [ ] **Step 1: 创建 `include/hal/arch.h`**

```c
#pragma once

#if defined(RISCV)
#include "hal/arch/rv.h"
#elif defined(LOONGARCH)
#include "hal/arch/la.h"
#else
#error "Unknown architecture: define RISCV or LOONGARCH"
#endif
```

- [ ] **Step 2: 创建 `include/hal/arch/rv.h`**

```c
#pragma once

// 中断控制
static inline void hal_intr_on(void) { w_sstatus(r_sstatus() | SSTATUS_SIE); }
static inline void hal_intr_off(void) { w_sstatus(r_sstatus() & ~SSTATUS_SIE); }
static inline int hal_intr_get(void) {
    uint64 x = r_sstatus();
    return (x & SSTATUS_SIE) != 0;
}

// 时间
static inline uint64 hal_r_time(void) {
    uint64 x;
    asm volatile("csrr %0, time" : "=r"(x));
    return x;
}

// hart ID
static inline uint64 hal_r_tp(void) {
    uint64 x;
    asm volatile("mv %0, tp" : "=r"(x));
    return x;
}
static inline void hal_w_tp(uint64 x) { asm volatile("mv tp, %0" : : "r"(x)); }

// TLB
static inline void hal_tlb_flush(void) {
    asm volatile("sfence.vma zero, zero");
}
```

- [ ] **Step 3: 创建 `include/hal/arch/la.h`**

```c
#pragma once

// 中断控制
static inline void hal_intr_on(void) { w_csr_crmd(r_csr_crmd() | CSR_CRMD_IE); }
static inline void hal_intr_off(void) { w_csr_crmd(r_csr_crmd() & ~CSR_CRMD_IE); }
static inline int hal_intr_get(void) {
    uint32 x = r_csr_crmd();
    return (x & CSR_CRMD_IE) != 0;
}

// 时间
static uint64 __attribute__((unused)) rdtime(void) {
    int rID = 0;
    uint64 val = 0;
    asm volatile("rdtime.d %0, %1 \n\t" : "=r"(val), "=r"(rID) :);
    return val;
}
static inline uint64 hal_r_time(void) { return rdtime(); }

// hart ID
static inline uint64 hal_r_tp(void) {
    uint64 x;
    asm volatile("addi.d %0, $tp, 0" : "=r"(x));
    return x;
}
static inline void hal_w_tp(uint64 x) { asm volatile("addi.d $tp, %0, 0" : : "r"(x)); }

// TLB — LoongArch 用 invtlb 刷新所有表项
static inline void hal_tlb_flush(void) {
    asm volatile("invtlb 0, $zero, $zero");
}
```

---

### Task 2: 创建 HAL ops 接口头文件

**Files:**
- Create: `include/hal/blkdev.h`
- Create: `include/hal/uart.h`
- Create: `include/hal/intr.h`

- [ ] **Step 1: 创建 `include/hal/blkdev.h`**

```c
#pragma once

#include "types.h"
#include "fs/buf.h"

struct hal_blkdev_ops {
    int  (*init)(void);
    int  (*read)(uint32 blk_id, void *buf, uint32 blk_cnt);
    int  (*write)(uint32 blk_id, const void *buf, uint32 blk_cnt);
    void (*intr_handler)(void);
    void (*rw)(struct buf *b, int write);
};

void hal_blkdev_register(const struct hal_blkdev_ops *ops);
const struct hal_blkdev_ops *hal_blkdev_get(void);
```

- [ ] **Step 2: 创建 `include/hal/uart.h`**

```c
#pragma once

struct hal_uart_ops {
    void (*init)(void);
    void (*putc)(int c);
    int  (*getc)(void);
    void (*intr_handler)(void);
};

void hal_uart_register(const struct hal_uart_ops *ops);
const struct hal_uart_ops *hal_uart_get(void);
```

- [ ] **Step 3: 创建 `include/hal/intr.h`**

```c
#pragma once

#include "types.h"

struct hal_intr_ops {
    void (*init)(void);
    void (*enable)(uint32 irq);
    int  (*claim)(void);
    void (*complete)(uint64 irq);
};

void hal_intr_register(const struct hal_intr_ops *ops);
const struct hal_intr_ops *hal_intr_get(void);
```

---

### Task 3: 创建全局注册表 `kernel/hal/common.c`

**Files:**
- Create: `kernel/hal/common.c`

- [ ] **Step 1: 创建 `kernel/hal/common.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"
#include "types.h"

static const struct hal_blkdev_ops *blkdev_ops = NULL;
static const struct hal_uart_ops   *uart_ops   = NULL;
static const struct hal_intr_ops   *intr_ops   = NULL;

void hal_blkdev_register(const struct hal_blkdev_ops *ops) { blkdev_ops = ops; }
const struct hal_blkdev_ops *hal_blkdev_get(void) { return blkdev_ops; }

void hal_uart_register(const struct hal_uart_ops *ops) { uart_ops = ops; }
const struct hal_uart_ops *hal_uart_get(void) { return uart_ops; }

void hal_intr_register(const struct hal_intr_ops *ops) { intr_ops = ops; }
const struct hal_intr_ops *hal_intr_get(void) { return intr_ops; }
```

---

### Task 4: 创建平台初始化文件 `arch_init.c`

**Files:**
- Create: `kernel/hal/la/arch_init.c`
- Create: `kernel/hal/rv/arch_init.c`

- [ ] **Step 1: 创建 `kernel/hal/la/arch_init.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

// These are set in phase 2 & 3 when the actual drivers land.
// For now, just define the init function so the build works.

void hal_arch_init(void) {
    // ops registration will be filled in phase 2 & 3
}
```

- [ ] **Step 2: 创建 `kernel/hal/rv/arch_init.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

void hal_arch_init(void) {
    // ops registration will be filled in phase 2 & 3
}
```

---

### Task 5: 修改 `platform.h` 重定向到 HAL

**Files:**
- Modify: `include/platform.h`

- [ ] **Step 1: 在 `platform.h` 末尾添加 HAL include 并验证编译**

`platform.h` 不再是一个从头改写的文件，而是在文件末尾（`#endif` 前）加入 `#include "hal/arch.h"`，这样整个项目逐步过渡时不会断裂：

在 `platform.h` 第 565 行的 `#endif` 之前（即 `typedef uint64 *pagetable_t;` 之后，最后的 `#endif` 之前），插入一行：

```c
// HAL compatibility — new HAL wrappers are provided by include/hal/arch.h
#ifndef __ASSEMBLER__
#include "hal/arch.h"
#endif
```

- [ ] **Step 2: 编译验证 — LoongArch**

Run: `make kernel-la 2>&1 | tail -30`
Expected: 编译成功，无错误

- [ ] **Step 3: 编译验证 — RISC-V**

Run: `make kernel-rv 2>&1 | tail -30`
Expected: 编译成功，无错误

- [ ] **Step 4: Commit**

```bash
git add include/hal/ include/platform.h kernel/hal/
git commit -m "feat: add HAL framework — arch.h, ops interfaces, registry, platform init stubs"
```

---

## 阶段 2：迁移 UART

### Task 6: 创建 `kernel/hal/rv/uart.c`

**Files:**
- Create: `kernel/hal/rv/uart.c`
- Modify: `kernel/hal/rv/arch_init.c`

- [ ] **Step 1: 创建 `kernel/hal/rv/uart.c`**

把 `kernel/drive/uart.c` 中 RISC-V 相关的代码（generic path，非 VF2 分支）复制过来，并包装为 `hal_uart_ops`：

```c
// RISC-V UART — adapted from kernel/drive/uart.c (generic path)
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "lock/lock.h"
#include "proc/proc.h"
#include "defs.h"
#include "hal/uart.h"

// UART is at UART0, 1-byte stride on generic RV QEMU
#define Reg(reg) ((volatile unsigned char *)(UART0 + 1 * (reg)))

#define RHR 0
#define THR 0
#define IER 1
#define IER_RX_ENABLE (1 << 0)
#define IER_TX_ENABLE (1 << 1)
#define FCR 2
#define FCR_FIFO_ENABLE (1 << 0)
#define FCR_FIFO_CLEAR (3 << 1)
#define ISR 2
#define LCR 3
#define LCR_EIGHT_BITS (3 << 0)
#define LCR_BAUD_LATCH (1 << 7)
#define LSR 5
#define LSR_RX_READY (1 << 0)
#define LSR_TX_IDLE (1 << 5)

#define ReadReg(reg) (*(Reg(reg)))
#define WriteReg(reg, v) (*(Reg(reg)) = (v))

struct spinlock uart_tx_lock;
#define UART_TX_BUF_SIZE 32
char uart_tx_buf[UART_TX_BUF_SIZE];
uint64 uart_tx_w;
uint64 uart_tx_r;

extern volatile int panicked;

static void uartstart(void) {
    while (1) {
        if (uart_tx_w == uart_tx_r) {
            ReadReg(ISR);
            return;
        }
        if ((ReadReg(LSR) & LSR_TX_IDLE) == 0) return;
        int c = uart_tx_buf[uart_tx_r % UART_TX_BUF_SIZE];
        uart_tx_r += 1;
        wakeup(&uart_tx_r);
        WriteReg(THR, c);
    }
}

static void hal_uart_init(void) {
    WriteReg(IER, 0x00);
    WriteReg(LCR, LCR_BAUD_LATCH);
    WriteReg(0, 0x03);
    WriteReg(1, 0x00);
    WriteReg(LCR, LCR_EIGHT_BITS);
    WriteReg(FCR, FCR_FIFO_ENABLE | FCR_FIFO_CLEAR);
    WriteReg(IER, IER_TX_ENABLE | IER_RX_ENABLE);
    initlock(&uart_tx_lock, "uart");
}

static void hal_uart_putc(int c) {
    acquire(&uart_tx_lock);
    if (panicked) { for (;;); }
    while (uart_tx_w == uart_tx_r + UART_TX_BUF_SIZE) {
        sleep(&uart_tx_r, &uart_tx_lock);
    }
    uart_tx_buf[uart_tx_w % UART_TX_BUF_SIZE] = c;
    uart_tx_w += 1;
    uartstart();
    release(&uart_tx_lock);
}

static void hal_uart_putc_sync(int c) {
    push_off();
    if (panicked) { for (;;); }
    while ((ReadReg(LSR) & LSR_TX_IDLE) == 0);
    WriteReg(THR, c);
    pop_off();
}

static int hal_uart_getc(void) {
    if (ReadReg(LSR) & 0x01) return ReadReg(RHR);
    return -1;
}

static void hal_uart_intr(void) {
    while (1) {
        int c = hal_uart_getc();
        if (c == -1) break;
        consoleintr(c);
    }
    acquire(&uart_tx_lock);
    uartstart();
    release(&uart_tx_lock);
}

static const struct hal_uart_ops rv_uart_ops = {
    .init         = hal_uart_init,
    .putc         = hal_uart_putc_sync,
    .getc         = hal_uart_getc,
    .intr_handler = hal_uart_intr,
};

void hal_uart_init_rv(void) {
    hal_uart_register(&rv_uart_ops);
}
```

- [ ] **Step 2: 更新 `kernel/hal/rv/arch_init.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

extern void hal_uart_init_rv(void);

void hal_arch_init(void) {
    hal_uart_init_rv();
}
```

---

### Task 7: 创建 `kernel/hal/la/uart.c`

**Files:**
- Create: `kernel/hal/la/uart.c`
- Modify: `kernel/hal/la/arch_init.c`

- [ ] **Step 1: 创建 `kernel/hal/la/uart.c`**

从 `kernel/drive/uart.c` 复制 LoongArch/LA2K1000 路径代码：

```c
// LoongArch UART — adapted from kernel/drive/uart.c (LA2K1000 path)
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "lock/lock.h"
#include "proc/proc.h"
#include "defs.h"
#include "hal/uart.h"

// LA2K1000: 1-byte register stride
#define Reg(reg) ((volatile unsigned char *)(UART0 + 1 * (reg)))

#define RHR 0
#define THR 0
#define IER 1
#define IER_RX_ENABLE (1 << 0)
#define FCR 2
#define FCR_FIFO_ENABLE (1 << 0)
#define FCR_FIFO_CLEAR (3 << 1)
#define ISR 2
#define MCR 4
#define MCR_OUT2 (1 << 3)
#define MCR_RTS (1 << 1)
#define MCR_DTR (1 << 0)
#define LSR 5
#define LSR_RX_READY (1 << 0)
#define LSR_TX_IDLE (1 << 5)

#define ReadReg(reg) (*(Reg(reg)))
#define WriteReg(reg, v) (*(Reg(reg)) = (v))

struct spinlock uart_tx_lock;
#define UART_TX_BUF_SIZE 32
char uart_tx_buf[UART_TX_BUF_SIZE];
uint64 uart_tx_w;
uint64 uart_tx_r;

extern volatile int panicked;

static void uartstart(void) {
    while (1) {
        if (uart_tx_w == uart_tx_r) {
            ReadReg(ISR);
            return;
        }
        if ((ReadReg(LSR) & LSR_TX_IDLE) == 0) return;
        int c = uart_tx_buf[uart_tx_r % UART_TX_BUF_SIZE];
        uart_tx_r += 1;
        wakeup(&uart_tx_r);
        WriteReg(THR, c);
    }
}

static void hal_uart_init(void) {
    WriteReg(IER, 0x00);
    WriteReg(FCR, FCR_FIFO_ENABLE | FCR_FIFO_CLEAR);
    WriteReg(MCR, MCR_OUT2 | MCR_RTS | MCR_DTR);
    WriteReg(IER, IER_RX_ENABLE);
    initlock(&uart_tx_lock, "uart");
}

static void hal_uart_putc(int c) {
    acquire(&uart_tx_lock);
    if (panicked) { for (;;); }
    while (uart_tx_w == uart_tx_r + UART_TX_BUF_SIZE) {
        sleep(&uart_tx_r, &uart_tx_lock);
    }
    uart_tx_buf[uart_tx_w % UART_TX_BUF_SIZE] = c;
    uart_tx_w += 1;
    uartstart();
    release(&uart_tx_lock);
}

static void hal_uart_putc_sync(int c) {
    push_off();
    if (panicked) { for (;;); }
    if (c == '\n') {
        while ((ReadReg(LSR) & LSR_TX_IDLE) == 0);
        WriteReg(THR, '\r');
    }
    while ((ReadReg(LSR) & LSR_TX_IDLE) == 0);
    WriteReg(THR, c);
    pop_off();
}

static int hal_uart_getc(void) {
    if (ReadReg(LSR) & 0x01) return ReadReg(RHR);
    return -1;
}

static void hal_uart_intr(void) {
    while (1) {
        int c = hal_uart_getc();
        if (c == -1) break;
        consoleintr(c);
    }
    acquire(&uart_tx_lock);
    uartstart();
    release(&uart_tx_lock);
}

static const struct hal_uart_ops la_uart_ops = {
    .init         = hal_uart_init,
    .putc         = hal_uart_putc_sync,
    .getc         = hal_uart_getc,
    .intr_handler = hal_uart_intr,
};

void hal_uart_init_la(void) {
    hal_uart_register(&la_uart_ops);
}
```

- [ ] **Step 2: 更新 `kernel/hal/la/arch_init.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

extern void hal_uart_init_la(void);

void hal_arch_init(void) {
    hal_uart_init_la();
}
```

---

### Task 8: 修改 `console.c` 使用 HAL uart ops

**Files:**
- Modify: `kernel/fs/console.c`

- [ ] **Step 1: 修改 `console.c`**

把 `console.c` 顶部的 `#include "platform.h"` 替换为 `#include "hal/arch.h"`，并把 `PUTCHAR` 宏改为使用 `hal_uart_get()->putc`：

```c
// 删除这些行:
// #include "platform.h"
// #ifdef RISCV
// #define PUTCHAR(c) SBI_PUTCHAR(c)
// #elif defined(LOONGARCH)
// #define PUTCHAR(c) uartputc_sync(c)
// #endif

// 替换为:
#include "hal/arch.h"
#include "hal/uart.h"
#define PUTCHAR(c) hal_uart_get()->putc(c)
```

`consoleinit()` 中 `uartinit()` 改为通过 HAL 调用：

```c
void consoleinit(void) {
    initlock(&cons.lock, "cons");

    // uartinit();  // 旧的
    hal_uart_get()->init();  // 新的

    devsw[CONSOLE].read = consoleread;
    devsw[CONSOLE].write = consolewrite;
}
```

- [ ] **Step 2: 编译验证双平台**

```bash
make kernel-la 2>&1 | tail -20
make kernel-rv 2>&1 | tail -20
```

Expected: 双平台编译通过。RV 平台可能有 `uartinit`/`uartintr`/`uartputc_sync` 符号冲突警告（来自旧的 `uart.c`），但阶段 2 结束时会删除 `uart.c`。

- [ ] **Step 3: 删除旧的 `kernel/drive/uart.c`**

```bash
git rm kernel/drive/uart.c
```

- [ ] **Step 4: 重新编译验证**

```bash
make kernel-la 2>&1 | tail -10
make kernel-rv 2>&1 | tail -10
```

Expected: 双平台编译通过，无符号冲突。

- [ ] **Step 5: Commit**

```bash
git add kernel/hal/la/uart.c kernel/hal/rv/uart.c kernel/hal/la/arch_init.c kernel/hal/rv/arch_init.c kernel/fs/console.c
git rm kernel/drive/uart.c
git commit -m "feat: migrate UART to HAL — la/rv split, console.c uses hal_uart_ops"
```

---

## 阶段 3：迁移中断控制器 + 块设备

### Task 9: 创建 `kernel/hal/rv/intr.c` — RV PLIC

**Files:**
- Create: `kernel/hal/rv/intr.c`
- Delete: `kernel/drive/rv/plic.c`
- Modify: `kernel/hal/rv/arch_init.c`

- [ ] **Step 1: 创建 `kernel/hal/rv/intr.c`**

```c
// RISC-V PLIC interrupt controller — adapted from kernel/drive/rv/plic.c
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "defs.h"
#include "hal/intr.h"

static void hal_intr_init(void) {
    *(uint32*)(PLIC + UART0_IRQ * 4) = 1;
    *(uint32*)(PLIC + VIRTIO0_IRQ * 4) = 1;
}

static void hal_intr_enable(uint32 irq) {
    int hart = cpuid();
    if (irq < 32)
        *(uint32*)PLIC_SENABLE(hart) |= (1u << irq);
    else
        *(uint32*)(PLIC_SENABLE(hart) + 4) |= (1u << (irq - 32));
}

static int hal_intr_claim(void) {
    int hart = cpuid();
    return *(uint32*)PLIC_SCLAIM(hart);
}

static void hal_intr_complete(uint64 irq) {
    int hart = cpuid();
    *(uint32*)PLIC_SCLAIM(hart) = (int)irq;
}

static void plicinithart(void) {
    int hart = cpuid();
#if defined(VF2)
    *(uint32*)PLIC_SENABLE(hart) = 0u;
    *(uint32*)(PLIC_SENABLE(hart) + 4) = 0u;
#else
    *(uint32*)PLIC_SENABLE(hart) = (1u << UART0_IRQ) | (1u << VIRTIO0_IRQ);
#endif
    *(uint32*)PLIC_SPRIORITY(hart) = 0;
}

static const struct hal_intr_ops rv_intr_ops = {
    .init     = hal_intr_init,
    .enable   = hal_intr_enable,
    .claim    = hal_intr_claim,
    .complete = hal_intr_complete,
};

void hal_intr_init_rv(void) {
    hal_intr_register(&rv_intr_ops);
    plicinithart();
}
```

- [ ] **Step 2: 更新 `kernel/hal/rv/arch_init.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

extern void hal_uart_init_rv(void);
extern void hal_intr_init_rv(void);

void hal_arch_init(void) {
    hal_uart_init_rv();
    hal_intr_init_rv();
}
```

---

### Task 10: 创建 `kernel/hal/la/intr.c` — LA ExtIOI

**Files:**
- Create: `kernel/hal/la/intr.c`
- Delete: `kernel/trap/la/extioi.c`
- Modify: `kernel/hal/la/arch_init.c`

- [ ] **Step 1: 创建 `kernel/hal/la/intr.c`**

```c
// LoongArch ExtIOI interrupt controller — adapted from kernel/trap/la/extioi.c
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "extioi.h"
#include "hal/intr.h"

static void hal_intr_init(void) {
    iocsr_writeq((0x1UL << UART0_IRQ) | (0x1UL << PCIE_IRQ),
                 LOONGARCH_IOCSR_EXTIOI_EN_BASE);
    iocsr_writeq(0x01UL, LOONGARCH_IOCSR_EXTIOI_MAP_BASE);
    iocsr_writeq(0x10000UL, LOONGARCH_IOCSR_EXTIOI_ROUTE_BASE);
    iocsr_writeq(0x1, LOONGARCH_IOCSR_EXRIOI_NODETYPE_BASE);
}

static void hal_intr_enable(uint32 irq) {
    // ExtIOI: enable via EN register (already set in init for UART/PCIE)
    uint64 cur = iocsr_readq(LOONGARCH_IOCSR_EXTIOI_EN_BASE);
    iocsr_writeq(cur | (1UL << irq), LOONGARCH_IOCSR_EXTIOI_EN_BASE);
}

static int hal_intr_claim(void) {
    return (int)iocsr_readq(LOONGARCH_IOCSR_EXTIOI_ISR_BASE);
}

static void hal_intr_complete(uint64 irq) {
    iocsr_writeq(irq, LOONGARCH_IOCSR_EXTIOI_ISR_BASE);
}

static const struct hal_intr_ops la_intr_ops = {
    .init     = hal_intr_init,
    .enable   = hal_intr_enable,
    .claim    = hal_intr_claim,
    .complete = hal_intr_complete,
};

void hal_intr_init_la(void) {
    hal_intr_register(&la_intr_ops);
}
```

- [ ] **Step 2: 更新 `kernel/hal/la/arch_init.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

extern void hal_uart_init_la(void);
extern void hal_intr_init_la(void);

void hal_arch_init(void) {
    hal_uart_init_la();
    hal_intr_init_la();
}
```

- [ ] **Step 3: Commit**

```bash
git add kernel/hal/la/intr.c kernel/hal/la/arch_init.c
git rm kernel/trap/la/extioi.c
git commit -m "feat: migrate LA ExtIOI to HAL — extioi wrapped as hal_intr_ops"
```

---

### Task 11: 修改 `trap/la/trap.c` 和 `trap/rv/trap.c` 使用 HAL intr

**Files:**
- Modify: `kernel/trap/la/trap.c`
- Modify: `kernel/trap/rv/trap.c`

- [ ] **Step 1: 修改 `kernel/trap/la/trap.c` 的 `devintr()`**

`devintr()` 中用 `hal_intr_get()` 替换 `extioi_claim()` / `extioi_complete()`：

```c
// 在 devintr() 中，将:
//   uint64 irq = extioi_claim();
// 替换为:
//   uint64 irq = hal_intr_get()->claim();

// 将:
//   extioi_complete(1UL << UART0_IRQ);
// 替换为:
//   hal_intr_get()->complete(1UL << UART0_IRQ);

// 将:
//   extioi_complete(irq);
// 替换为:
//   hal_intr_get()->complete(irq);
```

具体改动：
- 第 494 行: `uint64 irq = extioi_claim();` → `uint64 irq = hal_intr_get()->claim();`
- 第 502 行: `extioi_complete(1UL << UART0_IRQ);` → `hal_intr_get()->complete(1UL << UART0_IRQ);`
- 第 509 行: `apic_complete(irq);` (保留，apic 是 LA 特有的)
- 第 510 行: `extioi_complete(irq);` → `hal_intr_get()->complete(irq);`

在文件顶部添加 `#include "hal/intr.h"`

- [ ] **Step 2: 修改 `kernel/trap/rv/trap.c` 的 `devintr()`**

在 `devintr()` 中替换 `plic_claim()` / `plic_complete()`：

```c
// 将:
//   int irq = plic_claim();
// 替换为:
//   int irq = hal_intr_get()->claim();

// 将:
//   if (irq) plic_complete(irq);
// 替换为:
//   if (irq) hal_intr_get()->complete(irq);
```

具体改动：
- 第 283 行: `int irq = plic_claim();` → `int irq = hal_intr_get()->claim();`
- 第 304 行: `if (irq) plic_complete(irq);` → `if (irq) hal_intr_get()->complete(irq);`

在文件顶部添加 `#include "hal/intr.h"`

- [ ] **Step 3: 编译验证**

```bash
make kernel-la 2>&1 | tail -10
make kernel-rv 2>&1 | tail -10
```

Expected: 双平台编译通过

- [ ] **Step 4: 删除旧 PLIC 文件并 Commit**

```bash
git add kernel/hal/rv/intr.c kernel/hal/rv/arch_init.c kernel/trap/rv/trap.c
git rm kernel/drive/rv/plic.c
git commit -m "feat: migrate RV PLIC to HAL — plic wrapped as hal_intr_ops"
```

---

### Task 12: 修改 `boot/main.c` 调用 `hal_arch_init()`

**Files:**
- Modify: `boot/main.c`

- [ ] **Step 1: 在 `boot/main.c` 中加入 HAL 初始化**

`boot/main.c` 在 `main()` 中调用了 `plicinit()` + `plicinithart()` (RV path) 和 `extioi_init()` (LA path)。替换为统一的 `hal_arch_init()` 调用，并确保 platform init 在 console init 之前执行：

在 `boot/main.c` 中添加 `#include "hal/arch.h"`、`#include "hal/blkdev.h"`、`#include "hal/uart.h"`、`#include "hal/intr.h"`。

将：
```c
#ifdef RISCV
        plicinit();
        plicinithart();
#elif defined(LOONGARCH)
        extioi_init();
#endif
```

替换为：
```c
        hal_arch_init();            // register all platform ops
        hal_uart_get()->init();     // init UART
        hal_intr_get()->init();     // init interrupt controller
```

注意：`hal_uart_get()->init()` 和 `hal_intr_get()->init()` 需要在 `hal_arch_init()` 之后调用。

- [ ] **Step 2: 修改 `boot/2k1000/main-2k1000.c`**

将 `extioi_init()` 调用替换为：
```c
        hal_arch_init();
        hal_uart_get()->init();
        hal_intr_get()->init();
```

- [ ] **Step 3: 修改 `boot/vf2/main.c`**

将 `plicinit()` + `plicinithart()` 调用替换为：
```c
        hal_arch_init();
        hal_uart_get()->init();
        hal_intr_get()->init();
```

- [ ] **Step 4: 编译验证**

```bash
make kernel-la 2>&1 | tail -10
make kernel-rv 2>&1 | tail -10
```

Expected: 双平台编译通过

- [ ] **Step 5: Commit**

```bash
git add boot/main.c boot/2k1000/main-2k1000.c boot/vf2/main.c
git commit -m "feat: boot calls hal_arch_init() instead of plicinit/extioi_init"
```

---

### Task 13: 创建 `kernel/hal/rv/blkdev.c` — RV virtio-mmio

**Files:**
- Create: `kernel/hal/rv/blkdev.c`
- Delete: `kernel/drive/rv/virtio_disk.c`
- Modify: `kernel/hal/rv/arch_init.c`

- [ ] **Step 1: 创建 `kernel/hal/rv/blkdev.c`**

完整复制 `kernel/drive/rv/virtio_disk.c` 的全部内容，然后：

1. 把 `virtio_disk_init` 重命名为 `hal_blkdev_init`（static）
2. 把 `virtio_disk_rw` 重命名为 `hal_blkdev_rw`（static）
3. 把 `virtio_disk_intr` 重命名为 `hal_blkdev_intr`（static）
4. 添加 ops struct 和注册函数
5. 添加 `#include "hal/blkdev.h"`

关键代码（只列出新增/修改部分，主体逻辑不变）：

```c
#include "hal/blkdev.h"

// ... (所有现有代码主体不变，只改以下部分) ...

// 在文件末尾添加:
static struct hal_blkdev_ops rv_blkdev_ops = {
    .init         = virtio_disk_init,      // 保持原名
    .rw           = virtio_disk_rw,        // 保持原名
    .intr_handler = virtio_disk_intr,      // 保持原名
};

void hal_blkdev_init_rv(void) {
    hal_blkdev_register(&rv_blkdev_ops);
}
```

- [ ] **Step 3: 删除旧 RV virtio_disk.c 并 Commit**

```bash
git add kernel/hal/rv/blkdev.c kernel/hal/rv/arch_init.c
git rm kernel/drive/rv/virtio_disk.c
git commit -m "feat: migrate RV virtio disk to HAL — wrapped as hal_blkdev_ops"
```

**注意：这里不重命名现有函数**，因为它们被 `bio.c` 等文件直接调用。ops 表只是提供额外的间接访问。等阶段 4 清理时再统一改名。

- [ ] **Step 2: 更新 `kernel/hal/rv/arch_init.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

extern void hal_uart_init_rv(void);
extern void hal_intr_init_rv(void);
extern void hal_blkdev_init_rv(void);

void hal_arch_init(void) {
    hal_uart_init_rv();
    hal_intr_init_rv();
    hal_blkdev_init_rv();
}
```

---

### Task 14: 创建 `kernel/hal/la/blkdev.c` — LA virtio-blk-pci

**Files:**
- Create: `kernel/hal/la/blkdev.c`
- Delete: `kernel/drive/la/virtio_disk.c`
- Modify: `kernel/hal/la/arch_init.c`

- [ ] **Step 1: 创建 `kernel/hal/la/blkdev.c`**

完整复制 `kernel/drive/la/virtio_disk.c`，在末尾添加：

```c
#include "hal/blkdev.h"

static struct hal_blkdev_ops la_blkdev_ops = {
    .init         = virtio_disk_init,
    .rw           = virtio_disk_rw,
    .intr_handler = virtio_disk_intr,
};

void hal_blkdev_init_la(void) {
    hal_blkdev_register(&la_blkdev_ops);
}
```

- [ ] **Step 2: 更新 `kernel/hal/la/arch_init.c`**

```c
#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

extern void hal_uart_init_la(void);
extern void hal_intr_init_la(void);
extern void hal_blkdev_init_la(void);

void hal_arch_init(void) {
    hal_uart_init_la();
    hal_intr_init_la();
    hal_blkdev_init_la();
}
```

- [ ] **Step 3: 删除旧 LA virtio_disk.c 并 Commit**

```bash
git add kernel/hal/la/blkdev.c kernel/hal/la/arch_init.c
git rm kernel/drive/la/virtio_disk.c
git commit -m "feat: migrate LA virtio disk to HAL — wrapped as hal_blkdev_ops"
```

---

### Task 15: 清理 `bio.c` 的平台 `#ifdef`

**Files:**
- Modify: `kernel/fs/bio.c`

- [ ] **Step 1: 替换 `bio.c` 中的 `#ifdef` 块**

`kernel/fs/bio.c` 中有：
```c
#if defined(VF2) || defined(LA2K1000)
void ramdisk_rw(struct buf *b, int write);
#endif
```
和 `bread()`/`bwrite()` 中的：
```c
#if defined(VF2) || defined(LA2K1000)
    ramdisk_rw(b, 0);
#else
    virtio_disk_rw(b, 0);
#endif
```

替换为：
```c
#include "hal/blkdev.h"

// bread():
    if (!b->valid) {
        hal_blkdev_get()->rw(b, 0);
        b->valid = 1;
    }

// bwrite():
    hal_blkdev_get()->rw(b, 1);
```

删除顶部的 `#if defined(VF2) || defined(LA2K1000)` 声明。

- [ ] **Step 2: 编译验证**

```bash
make kernel-la 2>&1 | tail -10
make kernel-rv 2>&1 | tail -10
```

Expected: 双平台编译通过

- [ ] **Step 3: Commit**

```bash
git add kernel/hal/la/blkdev.c kernel/hal/rv/blkdev.c kernel/hal/la/arch_init.c kernel/hal/rv/arch_init.c kernel/fs/bio.c
git commit -m "feat: migrate block device to HAL — virtio wrapped as hal_blkdev_ops, bio.c cleaned"
```

---

## 阶段 4：清理扫尾

### Task 16: 批量替换 `#include "platform.h"` → `#include "hal/arch.h"`

**Files to modify:**
- `kernel/mm/vm.c`
- `kernel/mm/kalloc.c`
- `kernel/proc/proc.c`
- `kernel/proc/exec.c`
- `kernel/syscall/sysfile.c`
- `kernel/syscall/sysproc.c`
- `kernel/fs/VFS_block.c`
- `kernel/fs/vfs/file.c`
- `kernel/fs/vfs/fs.c`
- `kernel/fs/vfs/ops.c`
- `kernel/util/printf.c`
- `kernel/trap/signal.c`
- `kernel/lock/spinlock.c`

- [ ] **Step 1: 逐个替换**

对上述每个文件，将 `#include "platform.h"` 替换为 `#include "hal/arch.h"`。

如果文件还需要 `platform.h` 中 HAL 尚未覆盖的宏/函数（如 `virtio_disk_rw`、`plic_claim` 等），则改用对应的 HAL 头文件。

- [ ] **Step 2: 编译验证**

```bash
make kernel-la 2>&1 | tail -10
make kernel-rv 2>&1 | tail -10
```

Expected: 双平台编译通过。如有编译错误，根据缺失的符号添加对应的 `#include "hal/xxx.h"`。

- [ ] **Step 3: Commit**

```bash
git add kernel/
git commit -m "refactor: replace platform.h includes with hal/arch.h across kernel"
```

---

### Task 17: 删除 `platform.h` 和最终清理

**Files:**
- Delete: `include/platform.h`

- [ ] **Step 1: 删除 `platform.h`**

```bash
git rm include/platform.h
```

- [ ] **Step 2: 编译验证**

```bash
make kernel-la 2>&1 | tail -10
make kernel-rv 2>&1 | tail -10
```

Expected: 双平台编译通过。如有 missing include 错误，检查是否有文件还在 include platform.h。

- [ ] **Step 4: 最终 Commit**

```bash
git add -A
git commit -m "refactor: delete platform.h, remove legacy driver files — HAL migration complete"
```

---

## 验证检查表

全部任务完成后：

- [ ] `make kernel-rv` 编译成功
- [ ] `make kernel-la` 编译成功
- [ ] `include/platform.h` 已删除
- [ ] 所有 `#include "platform.h"` 已替换
- [ ] `bio.c` 中无 `#if defined(VF2) || defined(LA2K1000)` 分支
- [ ] `console.c` 使用 `hal_uart_ops`
- [ ] `trap/la/trap.c` 和 `trap/rv/trap.c` 使用 `hal_intr_ops` 静态调用
- [ ] `trap/la/trap.c` 和 `trap/rv/trap.c` 各自的 `trapinit()` 增加一行 `hal_intr_get()->init();`
