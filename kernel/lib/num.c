/* Integer printing helpers — freestanding, no libc */

#include "orion/lib/num.h"
#include "orion/drivers/serial.h"

static const char hex_digits[] = "0123456789abcdef";

void num_print_hex64(uint64_t val) {
    /* Print leading zeros up to 16 hex digits for consistency */
    bool started = false;
    for (int i = 60; i >= 0; i -= 4) {
        unsigned char nibble = (unsigned char)((val >> i) & 0xF);
        if (nibble != 0 || started || i == 0) {
            serial_putc((char)hex_digits[nibble]);
            started = true;
        }
    }
}

void num_print_dec64(uint64_t val) {
    char buf[20];
    int i = 0;
    if (val == 0) {
        serial_putc('0');
        return;
    }
    while (val > 0) {
        buf[i++] = (char)('0' + (val % 10));
        val /= 10;
    }
    while (i > 0) {
        serial_putc(buf[--i]);
    }
}

void num_print_dec64_s(int64_t val) {
    if (val < 0) {
        serial_putc('-');
        num_print_dec64((uint64_t)(-(val + 1)) + 1);
    } else {
        num_print_dec64((uint64_t)val);
    }
}