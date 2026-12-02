/* ORION Virtual-Memory-Backed Kernel Heap
 *
 * Mapped in the high-half kernel address space with:
 *   - Unmapped lower and upper guard pages
 *   - RW + NX permissions (W^X enforced via VMM)
 *   - 16-byte aligned allocations
 *   - Magic header validation, double-free rejection, and block coalescing
 */

#ifndef ORION_MM_HEAP_H
#define ORION_MM_HEAP_H

#include "orion/types.h"

#define KERNEL_HEAP_GUARD_LOW   0xFFFFFFFF90000000ULL
#define KERNEL_HEAP_BASE        0xFFFFFFFF90001000ULL
#define KERNEL_HEAP_INIT_BYTES  (256ULL * 1024ULL)       /* 256 KiB initial */
#define KERNEL_HEAP_MAX_BYTES   (16ULL * 1024ULL * 1024ULL) /* 16 MiB max */

struct heap_stats {
    uint64_t mapped_bytes;
    uint64_t used_bytes;
    uint64_t free_bytes;
    uint64_t alloc_count;
    uint64_t free_count;
    uint64_t active_allocs;
    uint64_t invalid_frees;
};

/* Initialize kernel heap (requires pmm_init() and vmm_init()).
 * Returns 0 on success, negative on failure.
 */
int heap_init(void);

/* Allocate size bytes (16-byte aligned). Returns NULL on OOM or size == 0. */
void *kmalloc(size_t size);

/* Allocate zero-initialized memory (16-byte aligned). */
void *kzalloc(size_t size);

/* Free memory previously returned by kmalloc/kzalloc.
 * Safely rejects NULL, out-of-bounds, corrupted headers, and double-frees.
 * Returns 0 on success (or NULL), -1 on invalid/double free.
 */
int kfree(void *ptr);

/* Retrieve heap usage statistics. */
void heap_get_stats(struct heap_stats *out);

#endif /* ORION_MM_HEAP_H */
