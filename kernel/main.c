/* ORION kernel main — Phase 2 minimal bootable kernel
 *
 * kmain is called from boot.asm (Limine v12.x entry point, takes no
 * arguments). The kernel finds Limine's request/response structures via
 * extern symbols defined in boot.asm:
 *   fb_response, mmap_response, rsdp_response, fw_response
 *
 * It initializes serial output, prints the boot banner, initializes the
 * framebuffer if available, validates and reports the Limine memory map,
 * then halts.
 */

#include "orion/types.h"
#include "orion/limine.h"
#include "orion/lib/num.h"
#include "orion/drivers/serial.h"
#include "orion/drivers/fb.h"
#include "orion/mm/memmap.h"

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

    /* Phase 2.1: Validate and report the Limine memory map */
    struct limine_memmap_response *mmap_resp =
        (struct limine_memmap_response *)mmap_response;

    serial_puts("memmap: about to call validate\n");
    serial_puts("memmap: mmap_resp=");
    num_print_hex64((uint64_t)mmap_resp);
    serial_putc('\n');

    if (!mmap_resp) {
        serial_puts("memmap: no response from Limine\n");
    } else {
        struct memmap_validation_result mmap_result;
        int rc = memmap_validate(mmap_resp, &mmap_result);

        serial_puts("memmap: validation returned code=");
        num_print_dec64((uint64_t)(rc < 0 ? -rc : rc));
        serial_putc('\n');

        memmap_report_serial(&mmap_result);

        memmap_validation_result_free(&mmap_result);
    }

    /* Halt — Phase 2.1 kernel does nothing further */
    __asm__ volatile ("cli\nhlt" : : : "memory");
    for (;;) {
        __asm__ volatile ("hlt");
    }
}