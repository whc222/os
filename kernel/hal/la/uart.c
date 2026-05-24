// LoongArch UART — adapted from kernel/drive/uart.c (LA2K1000 path)
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "hal/arch.h"
#include "lock/lock.h"
#include "proc/proc.h"
#include "defs.h"
#include "hal/uart.h"

// LA2K1000: 1-byte register stride
#define Reg(reg) ((volatile unsigned char *)(UART0 + 1 * (reg)))

#define RHR 0
#define THR 0
#define IER 1
#define IER_RX_ENABLE (1 << 0)
#define IER_TX_ENABLE (1 << 1)
#define FCR 2
#define LCR 3
#define LCR_EIGHT_BITS (3 << 0)
#define LCR_BAUD_LATCH (1 << 7)
#define FCR_FIFO_ENABLE (1 << 0)
#define FCR_FIFO_CLEAR (3 << 1)
#define ISR 2
#define MCR 4
#define MCR_OUT2 (1 << 3)
#define MCR_RTS (1 << 1)
#define MCR_DTR (1 << 0)
#define LSR 5
#define LSR_RX_READY (1 << 0)
#define LSR_TX_IDLE (1 << 5)

#define ReadReg(reg) (*(Reg(reg)))
#define WriteReg(reg, v) (*(Reg(reg)) = (v))

struct spinlock uart_tx_lock;
#define UART_TX_BUF_SIZE 32
char uart_tx_buf[UART_TX_BUF_SIZE];
uint64 uart_tx_w;
uint64 uart_tx_r;

extern volatile int panicked;

static void uartstart(void) {
    while (1) {
        if (uart_tx_w == uart_tx_r) {
            ReadReg(ISR);
            return;
        }
        if ((ReadReg(LSR) & LSR_TX_IDLE) == 0) return;
        int c = uart_tx_buf[uart_tx_r % UART_TX_BUF_SIZE];
        uart_tx_r += 1;
        wakeup(&uart_tx_r);
        WriteReg(THR, c);
    }
}

static void hal_uart_init(void) {
#ifdef LA2K1000
    WriteReg(IER, 0x00);
    WriteReg(FCR, FCR_FIFO_ENABLE | FCR_FIFO_CLEAR);
    WriteReg(MCR, MCR_OUT2 | MCR_RTS | MCR_DTR);
    WriteReg(IER, IER_RX_ENABLE);
#else
    // Generic 16550 init for QEMU LA
    WriteReg(IER, 0x00);
    WriteReg(LCR, LCR_BAUD_LATCH);
    WriteReg(0, 0x03);
    WriteReg(1, 0x00);
    WriteReg(LCR, LCR_EIGHT_BITS);
    WriteReg(FCR, FCR_FIFO_ENABLE | FCR_FIFO_CLEAR);
    WriteReg(IER, IER_TX_ENABLE | IER_RX_ENABLE);
#endif
    initlock(&uart_tx_lock, "uart");
}

static void hal_uart_putc_sync(int c) {
    push_off();
    if (panicked) { for (;;); }
#ifdef LA2K1000
    if (c == '\n') {
        while ((ReadReg(LSR) & LSR_TX_IDLE) == 0);
        WriteReg(THR, '\r');
    }
#endif
    while ((ReadReg(LSR) & LSR_TX_IDLE) == 0);
    WriteReg(THR, c);
    pop_off();
}

static int hal_uart_getc(void) {
    if (ReadReg(LSR) & 0x01) return ReadReg(RHR);
    return -1;
}

static void hal_uart_intr(void) {
    while (1) {
        int c = hal_uart_getc();
        if (c == -1) break;
        consoleintr(c);
    }
    acquire(&uart_tx_lock);
    uartstart();
    release(&uart_tx_lock);
}

static const struct hal_uart_ops la_uart_ops = {
    .init         = hal_uart_init,
    .putc         = hal_uart_putc_sync,
    .getc         = hal_uart_getc,
    .intr_handler = hal_uart_intr,
};

void hal_uart_init_la(void) {
    hal_uart_register(&la_uart_ops);
}
