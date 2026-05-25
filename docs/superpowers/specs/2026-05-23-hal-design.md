# HAL 硬件抽象层设计

## 目标

为 xv6 操作系统构建中等粒度的硬件抽象层，支持 LoongArch (2K1000) 和 RISC-V 双平台，消除 `platform.h` 中的 `#ifdef` 分支，统一块设备、串口、中断控制器的驱动接口。

## 架构

```
上层代码 (syscall / proc / fs / VFS)
        │
HAL 接口层 (include/hal/)
  ┌──────────┐ ┌──────────┐ ┌──────────┐ ┌──────────┐
  │ arch.h   │ │ blkdev.h │ │ uart.h   │ │ intr.h   │
  │(inline)  │ │(ops 表)  │ │(ops 表)  │ │(ops 表)  │
  └──────────┘ └──────────┘ └──────────┘ └──────────┘
        │
HAL 平台实现 (kernel/hal/)
  ┌─────────────────┐  ┌─────────────────┐
  │      la/        │  │      rv/        │
  │ arch + uart     │  │ arch + uart     │
  │ + blk + intr    │  │ + blk + intr    │
  └─────────────────┘  └─────────────────┘
        │
现有驱动 (kernel/drive/) → 逐步迁入 HAL，目录最终废弃
```

- **CPU 核心**（中断开关、CSR、TLB、页表）：`static inline`，编译期通过 `HAL_ARCH_LA` / `HAL_ARCH_RV` 宏选择平台头文件
- **块设备、UART、中断控制器**：ops 表，运行期注册，调用频率低，统一接口优先

## 接口设计

### 1. `include/hal/arch.h` — CPU 核心 (static inline)

```c
// 中断控制
void hal_intr_on(void);
void hal_intr_off(void);
int  hal_intr_get(void);

// 系统寄存器
uint64 hal_r_time(void);
uint64 hal_r_tp(void);
void   hal_w_tp(uint64);

// TLB
void hal_tlb_flush(void);

// PTE 操作宏 + pte_t / pagetable_t 类型定义
```

实现文件：
- `include/hal/arch/la.h` — LoongArch inline 实现
- `include/hal/arch/rv.h` — RISC-V inline 实现

### 2. `include/hal/blkdev.h` — 块设备 (ops 表)

```c
struct hal_blkdev_ops {
    int  (*init)(void);
    int  (*read)(uint32 blk_id, void *buf, uint32 blk_cnt);
    int  (*write)(uint32 blk_id, const void *buf, uint32 blk_cnt);
    void (*intr_handler)(void);
};

void hal_blkdev_register(const struct hal_blkdev_ops *ops);
const struct hal_blkdev_ops *hal_blkdev_get(void);
```

### 3. `include/hal/uart.h` — 串口 (ops 表)

```c
struct hal_uart_ops {
    void (*init)(void);
    void (*putc)(char c);
    int  (*getc)(void);
    void (*intr_handler)(void);
};

void hal_uart_register(const struct hal_uart_ops *ops);
const struct hal_uart_ops *hal_uart_get(void);
```

### 4. `include/hal/intr.h` — 中断控制器 (ops 表)

```c
struct hal_intr_ops {
    void (*init)(void);
    void (*enable)(uint32 irq);
    void (*disable)(uint32 irq);
    int  (*claim)(void);
    void (*complete)(uint32 irq);
};

void hal_intr_register(const struct hal_intr_ops *ops);
const struct hal_intr_ops *hal_intr_get(void);
```

### 目标：消除 `platform.h`

改造后 `platform.h` 只剩 `#include "hal/arch.h"`，最终各文件直接引用 HAL 头文件后删除 `platform.h`。

## 迁移步骤（4 阶段）

### 阶段 1：搭建 HAL 框架（不改行为）

- 创建 `include/hal/arch.h`、`include/hal/arch/la.h`、`include/hal/arch/rv.h`
- 创建 `include/hal/blkdev.h`、`include/hal/uart.h`、`include/hal/intr.h`
- 创建 `kernel/hal/common.c` — 全局注册表
- 创建 `kernel/hal/la/` 和 `kernel/hal/rv/`，各自包含 `arch_init.c`（注册本平台 ops）
- 修改 `Makefile` 加入 HAL 编译规则
- 验证双平台编译通过

### 阶段 2：迁移 UART

- 提取 `uart.c` 中 LA/RV 差异到 `kernel/hal/la/uart.c` 和 `kernel/hal/rv/uart.c`
- `console.c` 改用 `hal_uart_ops`
- 删除或废弃 `uart.c`

### 阶段 3：迁移中断控制器 + 块设备

- RV `plic.c` 和 LA `extioi.c`/`iointc-2k1000.c` 封装为 `hal_intr_ops`
- 两个 `virtio_disk.c` 封装为 `hal_blkdev_ops`
- `bio.c`、`VFS_block.c` 中平台 `#ifdef` 用 HAL 接口替代

### 阶段 4：清理扫尾

- 批量替换 `#include "platform.h"` → `#include "hal/xxx.h"`
- 删除 `platform.h`
- 清理 `kernel/drive/` 中已迁移代码

## 不变的东西

- VFS 层接口保持不变，后续阶段再扩展 ext2/FAT32
- 现有驱动目录 `kernel/drive/` 在阶段 3 之前继续工作
- 构建系统 `Makefile` 的 `-la.o`/`-rv.o` 后缀模式保持不变
