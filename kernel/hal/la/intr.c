// LoongArch ExtIOI interrupt controller — adapted from kernel/trap/la/extioi.c
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "hal/arch.h"
#include "extioi.h"
#include "hal/intr.h"
#include "dev/pci/pci.h"

static void hal_intr_init(void) {
    iocsr_writeq((0x1UL << UART0_IRQ) | (0x1UL << PCIE_IRQ),
                 LOONGARCH_IOCSR_EXTIOI_EN_BASE);
    iocsr_writeq(0x01UL, LOONGARCH_IOCSR_EXTIOI_MAP_BASE);
    iocsr_writeq(0x10000UL, LOONGARCH_IOCSR_EXTIOI_ROUTE_BASE);
    iocsr_writeq(0x1, LOONGARCH_IOCSR_EXRIOI_NODETYPE_BASE);
}

static void hal_intr_enable(uint32 irq) {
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
