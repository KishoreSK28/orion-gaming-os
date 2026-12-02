/* ORION x86_64 IDT & Interrupt Dispatcher implementation */

#include "orion/arch/x86_64/idt.h"
#include "orion/arch/x86_64/gdt.h"
#include "orion/drivers/serial.h"
#include "orion/lib/num.h"
#include "orion/proc/proc.h"

struct __attribute__((packed)) idt_entry {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;
    uint8_t  type_attr;
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
};

struct __attribute__((packed)) idt_ptr {
    uint16_t limit;
    uint64_t base;
};

extern uint64_t isr_stub_table[48];
extern uint64_t isr_syscall_stub;

static struct idt_entry idt[IDT_ENTRIES] __attribute__((aligned(16)));
static irq_handler_t irq_handlers[16];
static syscall_gate_t syscall_handler = NULL;
static bool ready = false;

static void idt_set_gate(uint8_t vec, uint64_t handler, uint8_t type_attr, uint8_t ist) {
    idt[vec].offset_low  = (uint16_t)(handler & 0xFFFFULL);
    idt[vec].selector    = GDT_SEL_KERNEL_CODE;
    idt[vec].ist         = ist & 0x07U;
    idt[vec].type_attr   = type_attr;
    idt[vec].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFFULL);
    idt[vec].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFFULL);
    idt[vec].reserved    = 0;
}

static inline uint64_t read_cr2(void) {
    uint64_t val;
    __asm__ volatile ("mov %%cr2, %0" : "=r"(val));
    return val;
}

void idt_init(void) {
    for (int i = 0; i < IDT_ENTRIES; i++) {
        idt_set_gate((uint8_t)i, 0, 0, 0);
    }
    for (int i = 0; i < 16; i++) {
        irq_handlers[i] = NULL;
    }

    /* Vectors 0..31: CPU exceptions (vector 8 #DF uses IST1) */
    for (int i = 0; i < 32; i++) {
        uint8_t ist = (i == 8) ? 1U : 0U;
        idt_set_gate((uint8_t)i, isr_stub_table[i], 0x8EU, ist);
    }

    /* Vectors 32..47: Hardware IRQs 0..15 */
    for (int i = 32; i < 48; i++) {
        idt_set_gate((uint8_t)i, isr_stub_table[i], 0x8EU, 0U);
    }

    /* Vector 0x80: Syscall interrupt gate (DPL=3 accessible from Ring 3) */
    idt_set_gate(IDT_SYSCALL_VECTOR, isr_syscall_stub, 0xEEU, 0U);

    struct idt_ptr idtr;
    idtr.limit = (uint16_t)(sizeof(idt) - 1);
    idtr.base  = (uint64_t)&idt[0];

    __asm__ volatile ("lidt %0" : : "m"(idtr) : "memory");
    ready = true;
}

int idt_register_irq(uint8_t irq, irq_handler_t handler) {
    if (irq >= 16) {
        return -1;
    }
    irq_handlers[irq] = handler;
    return 0;
}

void idt_register_syscall(syscall_gate_t handler) {
    syscall_handler = handler;
}

bool idt_is_ready(void) {
    return ready;
}

void orion_interrupt_dispatch(struct interrupt_frame *frame) {
    uint64_t vec = frame->vector;

    /* Software Syscall (int 0x80) */
    if (vec == IDT_SYSCALL_VECTOR) {
        if (syscall_handler) {
            syscall_handler(frame);
        } else {
            frame->rax = (uint64_t)-1;
        }
        return;
    }

    /* Hardware IRQs (vectors 32..47) */
    if (vec >= IDT_IRQ_BASE && vec < IDT_IRQ_BASE + 16) {
        uint8_t irq = (uint8_t)(vec - IDT_IRQ_BASE);
        if (irq_handlers[irq]) {
            irq_handlers[irq](frame);
        }
        return;
    }

    /* Ring 3 User-Mode Fault Containment:
     * If the fault originated in Ring 3 (CS & 3 == 3), terminate ONLY the
     * offending user process and keep the Ring 0 kernel alive.
     */
    if ((frame->cs & 3ULL) == 3ULL) {
        uint64_t cr2 = (vec == 14) ? read_cr2() : 0ULL;
        proc_kill_current_fault(vec, frame->error_code, cr2);
        return;
    }

    /* Fatal Ring 0 CPU Exception (vectors 0..31) */
    serial_puts("\n[PANIC] CPU Exception vec=");
    num_print_dec64(vec);
    serial_puts(" err=");
    num_print_hex64(frame->error_code);
    serial_puts(" rip=");
    num_print_hex64(frame->rip);
    if (vec == 14) {
        serial_puts(" cr2=");
        num_print_hex64(read_cr2());
    }
    serial_putc('\n');

    __asm__ volatile ("cli\nhlt" : : : "memory");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}
