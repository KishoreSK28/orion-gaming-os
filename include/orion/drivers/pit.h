/* ORION Programmable Interval Timer (8253/8254 PIT) Driver */

#ifndef ORION_DRIVERS_PIT_H
#define ORION_DRIVERS_PIT_H

#include "orion/types.h"

#define PIT_DEFAULT_HZ  100U

/* Initialize PIT channel 0 to fire IRQ0 at hz ticks per second. */
void pit_init(uint32_t hz);

/* Return monotonic tick count since pit_init(). */
uint64_t pit_ticks(void);

/* Return elapsed uptime in milliseconds since pit_init(). */
uint64_t pit_uptime_ms(void);

#endif /* ORION_DRIVERS_PIT_H */
