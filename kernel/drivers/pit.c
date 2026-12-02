/* ORION 8253/8254 PIT Timer Driver implementation */

#include "orion/drivers/pit.h"
#include "orion/arch/x86_64/idt.h"
#include "orion/arch/x86_64/pic.h"

#define PIT_BASE_FREQ  1193182U
#define PIT_CH0_DATA   0x40
#define PIT_CMD_PORT   0x43
#define PIT_MODE_RATE  0x36 /* Channel 0, lobyte/hibyte, mode 3 square wave */

static volatile uint64_t ticks = 0;
static uint32_t current_hz = PIT_DEFAULT_HZ;

static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile ("outb %0, %1" : : "a"(val), "Nd"(port));
}

static void pit_irq_handler(struct interrupt_frame *frame) {
    (void)frame;
    ticks++;
    pic_send_eoi(0);
}

void pit_init(uint32_t hz) {
    if (hz < 19U) {
        hz = 19U;
    }
    if (hz > 1000U) {
        hz = 1000U;
    }
    current_hz = hz;
    ticks = 0;

    uint32_t divisor = PIT_BASE_FREQ / hz;
    if (divisor > 0xFFFFU) {
        divisor = 0xFFFFU;
    }

    idt_register_irq(0, pit_irq_handler);

    outb(PIT_CMD_PORT, PIT_MODE_RATE);
    outb(PIT_CH0_DATA, (uint8_t)(divisor & 0xFFU));
    outb(PIT_CH0_DATA, (uint8_t)((divisor >> 8) & 0xFFU));

    pic_unmask_irq(0);
}

uint64_t pit_ticks(void) {
    return ticks;
}

uint64_t pit_uptime_ms(void) {
    return (ticks * 1000ULL) / (uint64_t)current_hz;
}
