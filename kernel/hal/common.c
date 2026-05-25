#include "hal/blkdev.h"
#include "hal/uart.h"
#include "hal/intr.h"
#include "types.h"

static const struct hal_blkdev_ops *blkdev_ops = NULL;
static const struct hal_uart_ops   *uart_ops   = NULL;
static const struct hal_intr_ops   *intr_ops   = NULL;

void hal_blkdev_register(const struct hal_blkdev_ops *ops) { blkdev_ops = ops; }
const struct hal_blkdev_ops *hal_blkdev_get(void) { return blkdev_ops; }

void hal_uart_register(const struct hal_uart_ops *ops) { uart_ops = ops; }
const struct hal_uart_ops *hal_uart_get(void) { return uart_ops; }

void hal_intr_register(const struct hal_intr_ops *ops) { intr_ops = ops; }
const struct hal_intr_ops *hal_intr_get(void) { return intr_ops; }
