/* ORION x86_64 Global Descriptor Table (GDT) and 64-bit TSS */

#ifndef ORION_ARCH_X86_64_GDT_H
#define ORION_ARCH_X86_64_GDT_H

#include "orion/types.h"

#define GDT_SEL_NULL        0x00
#define GDT_SEL_KERNEL_CODE 0x08
#define GDT_SEL_KERNEL_DATA 0x10
#define GDT_SEL_USER_CODE   0x18
#define GDT_SEL_USER_DATA   0x20
#define GDT_SEL_TSS         0x28

#define GDT_USER_CS         (GDT_SEL_USER_CODE | 3) /* 0x1B */
#define GDT_USER_DS         (GDT_SEL_USER_DATA | 3) /* 0x23 */

/* Initialize and load the 64-bit GDT and TSS (with IST1 Double-Fault stack). */
void gdt_init(void);

/* Update TSS RSP0 (kernel stack used when transitioning from Ring 3 to Ring 0). */
void gdt_set_kernel_stack(uint64_t rsp0);

/* Returns true once GDT and TSS have been loaded. */
bool gdt_is_ready(void);

#endif /* ORION_ARCH_X86_64_GDT_H */
