#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "platform.h"
#include "defs.h"

void main(unsigned long hartid);

// entry.S needs one stack per CPU.
__attribute__((aligned(16))) char stack0[4096 * NCPU];

// entry.S jumps here in supervisor mode on stack0.
// For VF2, we don't use OpenSBI, so no SBI calls
void start(unsigned long hartid) {
    // VF2 启动方式：直接从u-boot跳转，不通过OpenSBI
    // 因此不能使用 SBI_PUTCHAR 等SBI调用
    
    // Supervisor: disable paging for now.
    w_satp(0);

    // enable some supervisor interrupt
    w_sie(r_sie() | SIE_SEIE | SIE_STIE);

    // save hartid passed from u-boot
    w_tp(hartid);

    // enable supervisor mode deref user pointers.
    w_sstatus(r_sstatus() | SSTATUS_SUM);

    main(hartid);
}