#ifndef ORION_DRIVERS_SERIAL_H
#define ORION_DRIVERS_SERIAL_H

#include "orion/types.h"

/* Serial (UART) driver — primary debug output (COM1 = 0x3F8) */

#define SERIAL_COM1 0x3F8

void serial_init(void);
void serial_putc(char c);
void serial_puts(const char *s);

#endif /* ORION_DRIVERS_SERIAL_H */