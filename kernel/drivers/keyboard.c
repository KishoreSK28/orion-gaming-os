/* ORION PS/2 Keyboard Driver implementation */

#include "orion/drivers/keyboard.h"
#include "orion/arch/x86_64/idt.h"
#include "orion/arch/x86_64/pic.h"

#define KBD_DATA_PORT   0x60
#define KBD_BUF_SIZE    128

static volatile char ring_buf[KBD_BUF_SIZE];
static volatile uint32_t head = 0;
static volatile uint32_t tail = 0;
static bool shift_held = false;
static bool ready = false;

static const char scancode_lower[128] = {
    0,  27, '1','2','3','4','5','6','7','8','9','0','-','=', '\b',
    '\t','q','w','e','r','t','y','u','i','o','p','[',']','\n', 0,
    'a','s','d','f','g','h','j','k','l',';','\'','`', 0, '\\',
    'z','x','c','v','b','n','m',',','.','/', 0, '*', 0, ' '
};

static const char scancode_upper[128] = {
    0,  27, '!','@','#','$','%','^','&','*','(',')','_','+', '\b',
    '\t','Q','W','E','R','T','Y','U','I','O','P','{','}','\n', 0,
    'A','S','D','F','G','H','J','K','L',':','"','~', 0, '|',
    'Z','X','C','V','B','N','M','<','>','?', 0, '*', 0, ' '
};

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static void ring_push(char c) {
    uint32_t next = (head + 1U) % KBD_BUF_SIZE;
    if (next != tail) {
        ring_buf[head] = c;
        head = next;
    }
}

void kbd_feed_scancode(uint8_t sc) {
    if (sc == 0x2A || sc == 0x36) {
        shift_held = true;
        return;
    }
    if (sc == 0xAA || sc == 0xB6) {
        shift_held = false;
        return;
    }
    if (sc & 0x80U) {
        return; /* Ignore key release */
    }
    if (sc < 128U) {
        char c = shift_held ? scancode_upper[sc] : scancode_lower[sc];
        if (c != 0) {
            ring_push(c);
        }
    }
}

static void kbd_irq_handler(struct interrupt_frame *frame) {
    (void)frame;
    uint8_t sc = inb(KBD_DATA_PORT);
    kbd_feed_scancode(sc);
    pic_send_eoi(1);
}

void kbd_init(void) {
    head = 0;
    tail = 0;
    shift_held = false;
    idt_register_irq(1, kbd_irq_handler);
    pic_unmask_irq(1);
    ready = true;
}

int kbd_getchar_nonblock(char *out_ch) {
    if (!out_ch || head == tail) {
        return 0;
    }
    *out_ch = ring_buf[tail];
    tail = (tail + 1U) % KBD_BUF_SIZE;
    return 1;
}

bool kbd_is_ready(void) {
    return ready;
}
