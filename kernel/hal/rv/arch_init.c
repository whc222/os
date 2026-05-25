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
