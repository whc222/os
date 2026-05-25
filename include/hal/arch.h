#pragma once

#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MIN(a, b) ((a) < (b) ? (a) : (b))

#if defined(RISCV)
#include "hal/arch/rv.h"
#elif defined(LOONGARCH)
#include "hal/arch/la.h"
#else
#error "Unknown architecture: define RISCV or LOONGARCH"
#endif

#ifndef __ASSEMBLER__
// Platform initialization — registers all HAL ops for this platform
void hal_arch_init(void);
#endif
