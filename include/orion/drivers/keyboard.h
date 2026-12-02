/* ORION PS/2 Keyboard Driver (IRQ1, Scancode Set 1 -> ASCII Ring Buffer) */

#ifndef ORION_DRIVERS_KEYBOARD_H
#define ORION_DRIVERS_KEYBOARD_H

#include "orion/types.h"

/* Initialize PS/2 keyboard IRQ1 handler and ring buffer. */
void kbd_init(void);

/* Inject a Set-1 scancode (used by IRQ1 and self-tests). */
void kbd_feed_scancode(uint8_t scancode);

/* Non-blocking pop of next ASCII character. Returns 1 if char read, 0 if empty. */
int kbd_getchar_nonblock(char *out_ch);

/* Returns true if IRQ1 handler is registered and ready. */
bool kbd_is_ready(void);

#endif /* ORION_DRIVERS_KEYBOARD_H */
