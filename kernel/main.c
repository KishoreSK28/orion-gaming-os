/* ORION kernel main — Phase 1 minimal bootable kernel
 *
 * kmain is called from boot.asm with RDI = pointer to limine_entry_point.
 * It initializes serial output, prints the boot banner, initializes the
 * framebuffer if available, then halts.
 */

#include "orion/types.h"
#include "orion/limine.h"
#include "orion/drivers/serial.h"
#include "orion/drivers/fb.h"

/* Defined in kernel/arch/x86_64/boot.asm — response pointer filled by Limine */
extern void *fb_response;

void kmain(struct limine_entry_point *limine_info) {
    /* Verify Limine magic (sanity check that we were booted by Limine) */
    if (limine_info->magic != 0xc7b1dd30df4c4b88ULL) {
        /* If we can't trust the boot info, still try serial */
    }

    /* Initialize primary debug output: serial */
    serial_init();
    serial_puts("ORION kernel loaded\n");

    /* Initialize framebuffer if Limine reported one */
    struct limine_framebuffer_response *fb_resp =
        (struct limine_framebuffer_response *)fb_response;
    fb_init(fb_resp);

    if (fb.available) {
        serial_puts("Framebuffer available: ");
        serial_puts("w=");
        /* simple hex print would go here; keep minimal in Phase 1 */
        serial_puts("h=\n");
        fb_clear(0x00101010);  /* Dark gray background */
    } else {
        serial_puts("No framebuffer reported by Limine\n");
    }

    /* Halt — Phase 1 kernel does nothing further */
    __asm__ volatile ("cli\nhlt" : : : "memory");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}