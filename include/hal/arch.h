#pragma once

#if defined(RISCV)
#include "hal/arch/rv.h"
#elif defined(LOONGARCH)
#include "hal/arch/la.h"
#else
#error "Unknown architecture: define RISCV or LOONGARCH"
#endif
