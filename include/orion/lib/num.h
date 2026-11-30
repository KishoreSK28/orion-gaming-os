#ifndef ORION_LIB_NUM_H
#define ORION_LIB_NUM_H

#include "orion/types.h"

/*
 * Integer printing helpers for serial output.
 * These are freestanding, no libc dependencies.
 */

/* Print an unsigned 64-bit value in hexadecimal (lowercase, no "0x" prefix). */
void num_print_hex64(uint64_t val);

/* Print an unsigned 64-bit value in decimal. */
void num_print_dec64(uint64_t val);

/* Print a signed 64-bit value in decimal. */
void num_print_dec64_s(int64_t val);

#endif /* ORION_LIB_NUM_H */