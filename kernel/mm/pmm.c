/* Physical Memory Manager (PMM) — Phase 2
 *
 * Bitmap-based 4 KiB physical page-frame allocator.
 *   - Bit = 1: frame is allocated / reserved
 *   - Bit = 0: frame is free and usable
 *   - Frame 0 (0x0) is always reserved (never returned as valid allocation).
 *   - Every allocated frame is zeroed via HHDM before returning.
 */

#include "orion/mm/pmm.h"

/* Support up to 16 GiB physical RAM (4M pages -> 512 KiB static bitmap) */
#define PMM_MAX_PAGES   (16ULL * 1024ULL * 1024ULL * 1024ULL / PAGE_SIZE)
#define PMM_BITMAP_BYTES (PMM_MAX_PAGES / 8ULL)

static uint8_t  pmm_bitmap[PMM_BITMAP_BYTES];
static uint64_t g_hhdm_offset = 0;
static uint64_t g_max_page = 0;
static uint64_t g_total_usable_pages = 0;
static uint64_t g_free_pages = 0;
static uint64_t g_next_hint = 1;

static inline bool bit_test(uint64_t page) {
    return (pmm_bitmap[page >> 3] & (uint8_t)(1U << (page & 7U))) != 0;
}

static inline void bit_set(uint64_t page) {
    pmm_bitmap[page >> 3] |= (uint8_t)(1U << (page & 7U));
}

static inline void bit_clear(uint64_t page) {
    pmm_bitmap[page >> 3] &= (uint8_t)~(1U << (page & 7U));
}

uint64_t pmm_hhdm_offset(void) {
    return g_hhdm_offset;
}

void *pmm_phys_to_virt(uint64_t phys) {
    return (void *)(phys + g_hhdm_offset);
}

int pmm_init(const struct memmap_validation_result *mmap, uint64_t hhdm_offset) {
    if (!mmap || !mmap->results || hhdm_offset == 0) {
        return -1;
    }

    g_hhdm_offset = hhdm_offset;
    g_max_page = 0;
    g_total_usable_pages = 0;
    g_free_pages = 0;
    g_next_hint = 1;

    /* Mark all frames reserved by default */
    for (uint64_t i = 0; i < PMM_BITMAP_BYTES; i++) {
        pmm_bitmap[i] = 0xFF;
    }

    /* Free only validated LIMINE_MEMMAP_USABLE 4 KiB-aligned regions */
    for (uint64_t i = 0; i < mmap->entry_count; i++) {
        const struct memmap_entry_result *e = &mmap->results[i];
        if (!e->valid || !e->usable) {
            continue;
        }

        /* Round start up and end down to 4 KiB boundaries */
        uint64_t start = (e->base + PAGE_SIZE - 1ULL) & ~(PAGE_SIZE - 1ULL);
        uint64_t end   = e->end & ~(PAGE_SIZE - 1ULL);
        if (end <= start) {
            continue;
        }

        uint64_t first_page = start / PAGE_SIZE;
        uint64_t last_page  = end / PAGE_SIZE;
        if (first_page == 0) {
            first_page = 1; /* Never allocate physical page 0 */
        }
        if (last_page > PMM_MAX_PAGES) {
            last_page = PMM_MAX_PAGES;
        }

        for (uint64_t p = first_page; p < last_page; p++) {
            if (bit_test(p)) {
                bit_clear(p);
                g_total_usable_pages++;
                g_free_pages++;
            }
        }
        if (last_page > g_max_page) {
            g_max_page = last_page;
        }
    }

    return (g_free_pages > 0) ? 0 : -2;
}

uint64_t pmm_alloc_page(void) {
    if (g_free_pages == 0 || g_max_page == 0) {
        return 0;
    }

    for (uint64_t pass = 0; pass < 2; pass++) {
        uint64_t start = (pass == 0) ? g_next_hint : 1;
        uint64_t end   = (pass == 0) ? g_max_page  : g_next_hint;

        for (uint64_t p = start; p < end; p++) {
            if (!bit_test(p)) {
                bit_set(p);
                g_free_pages--;
                g_next_hint = (p + 1 < g_max_page) ? (p + 1) : 1;

                uint64_t phys = p * PAGE_SIZE;
                uint64_t *virt = (uint64_t *)pmm_phys_to_virt(phys);
                for (uint64_t w = 0; w < PAGE_SIZE / 8ULL; w++) {
                    virt[w] = 0;
                }
                return phys;
            }
        }
    }
    return 0;
}

int pmm_free_page(uint64_t phys_addr) {
    if (phys_addr == 0 || (phys_addr & (PAGE_SIZE - 1ULL)) != 0) {
        return -1;
    }
    uint64_t page = phys_addr / PAGE_SIZE;
    if (page >= g_max_page) {
        return -1;
    }
    if (!bit_test(page)) {
        return -2; /* Double-free detected */
    }
    bit_clear(page);
    g_free_pages++;
    if (page < g_next_hint) {
        g_next_hint = page;
    }
    return 0;
}

void pmm_get_stats(struct pmm_stats *out) {
    if (!out) return;
    out->total_pages = g_total_usable_pages;
    out->free_pages  = g_free_pages;
    out->used_pages  = g_total_usable_pages - g_free_pages;
}
