/* ORION x86_64 8259A PIC implementation */

#include "orion/arch/x86_64/pic.h"

#define PIC1_CMD   0x20
#define PIC1_DATA  0x21
#define PIC2_CMD   0xA0
#define PIC2_DATA  0xA1

#define PIC_EOI    0x20
#define ICW1_INIT  0x10
#define ICW1_ICW4  0x01
#define ICW4_8086  0x01

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline void io_wait(void) {
    outb(0x80, 0);
}

void pic_remap(uint8_t master_offset, uint8_t slave_offset) {
    /* Start initialization cascade */
    outb(PIC1_CMD, ICW1_INIT | ICW1_ICW4); io_wait();
    outb(PIC2_CMD, ICW1_INIT | ICW1_ICW4); io_wait();

    /* Vector offsets */
    outb(PIC1_DATA, master_offset); io_wait();
    outb(PIC2_DATA, slave_offset);  io_wait();

    /* Cascade wiring: Slave on IRQ2 */
    outb(PIC1_DATA, 0x04); io_wait();
    outb(PIC2_DATA, 0x02); io_wait();

    /* 8086 mode */
    outb(PIC1_DATA, ICW4_8086); io_wait();
    outb(PIC2_DATA, ICW4_8086); io_wait();

    /* Mask all IRQs by default */
    outb(PIC1_DATA, 0xFF); io_wait();
    outb(PIC2_DATA, 0xFF); io_wait();
}

void pic_unmask_irq(uint8_t irq) {
    if (irq < 8) {
        uint8_t mask = inb(PIC1_DATA);
        outb(PIC1_DATA, (uint8_t)(mask & ~(1U << irq)));
    } else if (irq < 16) {
        /* Ensure cascade line IRQ2 on Master is unmasked */
        uint8_t m1 = inb(PIC1_DATA);
        outb(PIC1_DATA, (uint8_t)(m1 & ~(1U << 2)));
        uint8_t m2 = inb(PIC2_DATA);
        outb(PIC2_DATA, (uint8_t)(m2 & ~(1U << (irq - 8))));
    }
}

void pic_mask_irq(uint8_t irq) {
    if (irq < 8) {
        uint8_t mask = inb(PIC1_DATA);
        outb(PIC1_DATA, (uint8_t)(mask | (1U << irq)));
    } else if (irq < 16) {
        uint8_t mask = inb(PIC2_DATA);
        outb(PIC2_DATA, (uint8_t)(mask | (1U << (irq - 8))));
    }
}

void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        outb(PIC2_CMD, PIC_EOI);
    }
    outb(PIC1_CMD, PIC_EOI);
}
