#pragma once

struct hal_uart_ops {
    void (*init)(void);
    void (*putc)(int c);
    int  (*getc)(void);
    void (*intr_handler)(void);
};

void hal_uart_register(const struct hal_uart_ops *ops);
const struct hal_uart_ops *hal_uart_get(void);
