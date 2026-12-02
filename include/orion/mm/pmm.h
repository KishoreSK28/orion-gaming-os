#ifndef ORION_MM_PMM_H
#define ORION_MM_PMM_H

#include "orion/types.h"
#include "orion/mm/memmap.h"

#define PAGE_SIZE 4096ULL

struct pmm_stats {
    uint64_t total_pages;
    uint64_t used_pages;
    uint64_t free_pages;
};

/*
 * Initialize the bitmap physical page-frame allocator from a validated
 * Limine memory map and HHDM offset.
 * Returns 0 on success, negative on failure.
 */
int pmm_init(const struct memmap_validation_result *mmap, uint64_t hhdm_offset);

/* Allocate a single zero-initialized 4 KiB physical frame. Returns 0 on OOM. */
uint64_t pmm_alloc_page(void);

/* Free a previously allocated 4 KiB physical frame. Returns 0 on success, -1 on error/double-free. */
int pmm_free_page(uint64_t phys_addr);

/* Retrieve current page counts. */
void pmm_get_stats(struct pmm_stats *out);

/* Accessors for HHDM physical <-> virtual conversion. */
uint64_t pmm_hhdm_offset(void);
void *pmm_phys_to_virt(uint64_t phys);

#endif /* ORION_MM_PMM_H */
