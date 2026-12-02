/* ORION x86_64 Interrupt Descriptor Table (IDT) & Interrupt Dispatch */

#ifndef ORION_ARCH_X86_64_IDT_H
#define ORION_ARCH_X86_64_IDT_H

#include "orion/types.h"

#define IDT_ENTRIES         256
#define IDT_IRQ_BASE        32
#define IDT_SYSCALL_VECTOR  0x80

/* Register frame pushed by isr_common in kernel/arch/x86_64/isr.asm */
struct interrupt_frame {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector;
    uint64_t error_code;
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t rsp;
    uint64_t ss;
};

typedef void (*irq_handler_t)(struct interrupt_frame *frame);
typedef void (*syscall_gate_t)(struct interrupt_frame *frame);

/* Initialize and load the 256-entry 64-bit IDT. */
void idt_init(void);

/* Register a handler for hardware IRQ 0..15 (vectors 32..47). */
int idt_register_irq(uint8_t irq, irq_handler_t handler);

/* Register the software syscall handler for vector 0x80. */
void idt_register_syscall(syscall_gate_t handler);

/* Returns true once IDT is loaded. */
bool idt_is_ready(void);

#endif /* ORION_ARCH_X86_64_IDT_H */
