#ifndef ORION_DRIVERS_FB_H
#define ORION_DRIVERS_FB_H

#include "orion/types.h"
#include "orion/limine.h"

/* Framebuffer driver — secondary output, initialized if Limine reports one */

struct fb_info {
    volatile uint32_t *addr;
    uint64_t width;
    uint64_t height;
    uint64_t pitch;
    uint16_t bpp;
    bool available;
};

extern struct fb_info fb;

void fb_init(struct limine_framebuffer_response *fb_resp);
void fb_put_pixel(uint64_t x, uint64_t y, uint32_t color);
void fb_clear(uint32_t color);

#endif /* ORION_DRIVERS_FB_H */