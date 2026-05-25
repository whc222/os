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
