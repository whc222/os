#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"

extern void hal_uart_init_la(void);
extern void hal_intr_init_la(void);
extern void hal_blkdev_init_la(void);

void hal_arch_init(void) {
    hal_uart_init_la();
    hal_intr_init_la();
    // hal_blkdev_init_la(); // temporarily disabled for debugging
}
