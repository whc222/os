#pragma once

#include "types.h"

// Interrupt control — wraps existing platform.h functions
static inline void hal_intr_on(void) { intr_on(); }
static inline void hal_intr_off(void) { intr_off(); }
static inline int hal_intr_get(void) { return intr_get(); }

// Time
static inline uint64 hal_r_time(void) { return r_time(); }

// Hart ID (thread pointer)
static inline uint64 hal_r_tp(void) { return r_tp(); }
static inline void hal_w_tp(uint64 x) { /* LA: tp is set via addi.d in assembly */ }

// TLB flush
static inline void hal_tlb_flush(void) {
    asm volatile("invtlb 0, $zero, $zero");
}
