// RISC-V PLIC interrupt controller — adapted from kernel/drive/rv/plic.c
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "hal/arch.h"
#include "defs.h"
#include "hal/intr.h"

static void hal_intr_init(void) {
    *(uint32*)(PLIC + UART0_IRQ * 4)   = 1;
    *(uint32*)(PLIC + VIRTIO0_IRQ * 4) = 1;
    *(uint32*)(PLIC + VIRTIO1_IRQ * 4) = 1;
    *(uint32*)(PLIC + VIRTIO2_IRQ * 4) = 1;
    *(uint32*)(PLIC + VIRTIO3_IRQ * 4) = 1;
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

// Keep plicinithart() as public — it's called from boot/main.c
// until Task 12 migrates boot to hal_arch_init()
void plicinithart(void) {
    int hart = cpuid();
#if defined(VF2)
    *(uint32*)PLIC_SENABLE(hart) = 0u;
    *(uint32*)(PLIC_SENABLE(hart) + 4) = 0u;
#else
    *(uint32*)PLIC_SENABLE(hart) = (1u << UART0_IRQ) | (1u << VIRTIO0_IRQ) | (1u << VIRTIO1_IRQ) | (1u << VIRTIO2_IRQ) | (1u << VIRTIO3_IRQ);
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
}
