/* Minimal freestanding printf for kernel use */

#include "orion/types.h"
#include "orion/drivers/serial.h"

static void print_char(char c, void (*putc)(char)) {
    putc(c);
}

static void print_string(const char *s, void (*putc)(char)) {
    while (*s) putc(*s++);
}

static void print_hex(uint64_t val, void (*putc)(char)) {
    const char *digits = "0123456789abcdef";
    putc('0');
    putc('x');
    for (int i = 60; i >= 0; i -= 4) {
        putc(digits[(val >> i) & 0xF]);
    }
}

static void print_dec(uint64_t val, void (*putc)(char)) {
    char buf[20];
    int i = 0;
    if (val == 0) {
        putc('0');
        return;
    }
    while (val > 0) {
        buf[i++] = '0' + (val % 10);
        val /= 10;
    }
    while (i > 0) putc(buf[--i]);
}

void kprintf(void (*putc)(char), const char *fmt, ...) {
    /* Simple variadic handling using __builtin_va_list */
    __builtin_va_list args;
    __builtin_va_start(args, fmt);

    while (*fmt) {
        if (*fmt == '%') {
            fmt++;
            switch (*fmt) {
                case 'c': print_char((char)__builtin_va_arg(args, int), putc); break;
                case 's': print_string(__builtin_va_arg(args, char *), putc); break;
                case 'd': print_dec(__builtin_va_arg(args, uint64_t), putc); break;
                case 'x': print_hex(__builtin_va_arg(args, uint64_t), putc); break;
                case '%': putc('%'); break;
                default:  putc('?'); break;
            }
        } else {
            putc(*fmt);
        }
        fmt++;
    }

    __builtin_va_end(args);
}

void printk(const char *fmt, ...) {
    __builtin_va_list args;
    __builtin_va_start(args, fmt);

    /* We re-implement because we can't easily pass va_list to kprintf
       with the putc callback. Just handle %s and plain text here. */
    while (*fmt) {
        if (*fmt == '%') {
            fmt++;
            if (*fmt == 's') {
                serial_puts(__builtin_va_arg(args, char *));
            } else if (*fmt == '%') {
                serial_putc('%');
            }
        } else {
            serial_putc(*fmt);
        }
        fmt++;
    }

    __builtin_va_end(args);
}