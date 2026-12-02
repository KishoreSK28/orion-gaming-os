/* ORION x86_64 8259A Programmable Interrupt Controller (PIC) */

#ifndef ORION_ARCH_X86_64_PIC_H
#define ORION_ARCH_X86_64_PIC_H

#include "orion/types.h"

/* Remap Master PIC to vector 32..39 and Slave PIC to 40..47.
 * Masks all IRQs initially so drivers explicitly unmask only what they handle.
 */
void pic_remap(uint8_t master_offset, uint8_t slave_offset);

/* Unmask (enable) a specific hardware IRQ line (0..15). */
void pic_unmask_irq(uint8_t irq);

/* Mask (disable) a specific hardware IRQ line (0..15). */
void pic_mask_irq(uint8_t irq);

/* Send End-of-Interrupt (EOI) to Master (and Slave if irq >= 8). */
void pic_send_eoi(uint8_t irq);

#endif /* ORION_ARCH_X86_64_PIC_H */
