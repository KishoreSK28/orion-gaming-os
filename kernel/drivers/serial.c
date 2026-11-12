/* Serial driver — primary debug output (COM1 = 0x3F8) */

#include "orion/drivers/serial.h"
#include "orion/io.h"

/* UART registers (offset from base) */
#define UART_TX     0x00  /* Transmit holding register (DLAB=0) */
#define UART_IER    0x01  /* Interrupt enable register */
#define UART_FCR    0x02  /* FIFO control register */
#define UART_LCR    0x03  /* Line control register */
#define UART_LSR    0x05  /* Line status register */
#define UART_DLL    0x00  /* Divisor latch low (DLAB=1) */
#define UART_DLM    0x01  /* Divisor latch high (DLAB=1) */

void serial_init(void) {
    uint16_t port = SERIAL_COM1;

    /* Disable interrupts during init */
    outb(port + UART_IER, 0x00);

    /* Enable DLAB to set baud rate divisor */
    outb(port + UART_LCR, 0x80);

    /* Divisor = 3 => 38400 baud (115200 / 3) */
    outb(port + UART_DLL, 0x03);
    outb(port + UART_DLM, 0x00);

    /* 8 data bits, no parity, 1 stop bit, disable DLAB */
    outb(port + UART_LCR, 0x03);

    /* Enable FIFO, clear TX/RX queues, 14-byte threshold */
    outb(port + UART_FCR, 0xC7);

    /* Re-enable interrupts (receive data available) */
    outb(port + UART_IER, 0x01);
}

void serial_putc(char c) {
    uint16_t port = SERIAL_COM1;

    /* Wait until transmit holding register is empty (bit 5 of LSR) */
    while (!(inb(port + UART_LSR) & 0x20)) {
        /* spin */
    }

    outb(port + UART_TX, (uint8_t)c);
}

void serial_puts(const char *s) {
    while (*s) {
        serial_putc(*s);
        s++;
    }
}