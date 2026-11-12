/* Framebuffer driver — secondary output, initialized if Limine reports one */

#include "orion/drivers/fb.h"
#include "orion/io.h"

struct fb_info fb = {
    .addr = NULL,
    .width = 0,
    .height = 0,
    .pitch = 0,
    .bpp = 0,
    .available = false,
};

void fb_init(struct limine_framebuffer_response *fb_resp) {
    if (!fb_resp || fb_resp->framebuffer_count == 0 || !fb_resp->framebuffers) {
        return;
    }

    struct limine_framebuffer *fbfb = fb_resp->framebuffers[0];
    if (!fbfb || fbfb->bpp < 32) {
        /* We only support 32-bit pixel format for simplicity */
        return;
    }

    /* Map physical framebuffer address directly (identity-mapped by Limine) */
    fb.addr = (volatile uint32_t *)(uintptr_t)fbfb->address;
    fb.width = fbfb->width;
    fb.height = fbfb->height;
    fb.pitch = fbfb->pitch / 4;   /* Convert bytes-per-row to uint32_t count */
    fb.bpp = fbfb->bpp;
    fb.available = true;
}

void fb_put_pixel(uint64_t x, uint64_t y, uint32_t color) {
    if (!fb.available) return;
    if (x >= fb.width || y >= fb.height) return;

    uint64_t index = y * fb.pitch + x;
    fb.addr[index] = color;
}

void fb_clear(uint32_t color) {
    if (!fb.available) return;

    uint64_t pixels = fb.width * fb.height;
    for (uint64_t i = 0; i < pixels; i++) {
        fb.addr[i] = color;
    }
}