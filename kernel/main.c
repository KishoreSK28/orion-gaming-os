/* ORION kernel main — Phase 1 minimal bootable kernel
 *
 * kmain is called from boot.asm (Limine v12.x entry point, takes no
 * arguments). The kernel finds Limine's request/response structures via
 * extern symbols defined in boot.asm:
 *   fb_response, mmap_response, rsdp_response, fw_response
 *
 * It initializes serial output, prints the boot banner, initializes the
 * framebuffer if available, then halts.
 */

#include "orion/types.h"
#include "orion/limine.h"
#include "orion/drivers/serial.h"
#include "orion/drivers/fb.h"

/* Response pointers filled by Limine (defined in boot.asm) */
extern void *fb_response;
extern void *mmap_response;
extern void *rsdp_response;
extern void *fw_response;

void kmain(void) {
    /* Initialize primary debug output: serial */
    serial_init();
    serial_puts("ORION kernel loaded\n");

    /* Initialize framebuffer if Limine reported one */
    struct limine_framebuffer_response *fb_resp =
        (struct limine_framebuffer_response *)fb_response;
    fb_init(fb_resp);

    if (fb.available) {
        serial_puts("Framebuffer available\n");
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