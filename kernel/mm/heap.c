/* ORION Virtual-Memory-Backed Kernel Heap implementation */

#include "orion/mm/heap.h"
#include "orion/mm/pmm.h"
#include "orion/arch/x86_64/paging.h"

#define HEAP_MAGIC_ALLOC  0x4F52494F4E414C31ULL  /* "ORIONAL1" */
#define HEAP_MAGIC_FREE   0x4F52494F4E465230ULL  /* "ORIONFR0" */
#define HEAP_ALIGN        16ULL

/* 48-byte header (multiple of 16) ensures payload is always 16-byte aligned */
struct heap_block {
    uint64_t magic;
    size_t   size;
    uint32_t is_free;
    uint32_t reserved;
    struct heap_block *next;
    struct heap_block *prev;
    uint64_t guard;
};

_Static_assert((sizeof(struct heap_block) % HEAP_ALIGN) == 0,
               "heap_block header must be 16-byte aligned");

static struct heap_block *heap_head = NULL;
static struct heap_block *heap_tail = NULL;
static uint64_t heap_mapped_end = 0;
static bool heap_ready = false;

static struct heap_stats stats;

static inline size_t align_up16(size_t n) {
    return (n + (HEAP_ALIGN - 1)) & ~(HEAP_ALIGN - 1);
}

static int heap_grow(size_t min_bytes) {
    size_t pages = (min_bytes + sizeof(struct heap_block) + PAGE_SIZE - 1) / PAGE_SIZE;
    if (pages < 4) {
        pages = 4; /* Grow by at least 16 KiB */
    }
    uint64_t grow_bytes = (uint64_t)pages * PAGE_SIZE;

    if ((heap_mapped_end - KERNEL_HEAP_BASE) + grow_bytes > KERNEL_HEAP_MAX_BYTES) {
        return -1;
    }

    uint64_t region_start = heap_mapped_end;
    uint64_t pml4 = vmm_kernel_pml4();

    for (size_t i = 0; i < pages; i++) {
        uint64_t vaddr = region_start + (uint64_t)i * PAGE_SIZE;
        uint64_t phys = pmm_alloc_page();
        if (phys == 0) {
            /* Roll back partially mapped pages */
            for (size_t j = 0; j < i; j++) {
                uint64_t old_phys = 0;
                uint64_t rv = region_start + (uint64_t)j * PAGE_SIZE;
                if (vmm_unmap_page(pml4, rv, &old_phys) == VMM_OK) {
                    pmm_free_page(old_phys);
                }
            }
            return -1;
        }
        /* RW + NX (W^X enforced by VMM) */
        if (vmm_map_page(pml4, vaddr, phys, VMM_FLAG_WRITE) != VMM_OK) {
            pmm_free_page(phys);
            for (size_t j = 0; j < i; j++) {
                uint64_t old_phys = 0;
                uint64_t rv = region_start + (uint64_t)j * PAGE_SIZE;
                if (vmm_unmap_page(pml4, rv, &old_phys) == VMM_OK) {
                    pmm_free_page(old_phys);
                }
            }
            return -1;
        }
    }

    heap_mapped_end = region_start + grow_bytes;
    stats.mapped_bytes += grow_bytes;

    struct heap_block *blk = (struct heap_block *)region_start;
    blk->magic = HEAP_MAGIC_FREE;
    blk->size = (size_t)(grow_bytes - sizeof(struct heap_block));
    blk->is_free = 1;
    blk->reserved = 0;
    blk->next = NULL;
    blk->prev = heap_tail;
    blk->guard = 0xDEADBEEFCAFEBABEULL;

    if (!heap_head) {
        heap_head = blk;
        heap_tail = blk;
        stats.free_bytes += blk->size;
    } else if (heap_tail && heap_tail->is_free) {
        /* Coalesce newly mapped region directly into tail free block */
        heap_tail->size += grow_bytes;
        stats.free_bytes += grow_bytes;
    } else {
        heap_tail->next = blk;
        heap_tail = blk;
        stats.free_bytes += blk->size;
    }

    return 0;
}

int heap_init(void) {
    heap_head = NULL;
    heap_tail = NULL;
    heap_mapped_end = KERNEL_HEAP_BASE;
    heap_ready = false;

    stats.mapped_bytes = 0;
    stats.used_bytes = 0;
    stats.free_bytes = 0;
    stats.alloc_count = 0;
    stats.free_count = 0;
    stats.active_allocs = 0;
    stats.invalid_frees = 0;

    /* Ensure lower guard page is unmapped */
    uint64_t dummy_phys = 0;
    if (vmm_virt_to_phys(vmm_kernel_pml4(), KERNEL_HEAP_GUARD_LOW, &dummy_phys) == VMM_OK) {
        vmm_unmap_page(vmm_kernel_pml4(), KERNEL_HEAP_GUARD_LOW, NULL);
    }

    if (heap_grow(KERNEL_HEAP_INIT_BYTES) != 0) {
        return -1;
    }

    heap_ready = true;
    return 0;
}

void *kmalloc(size_t size) {
    if (!heap_ready || size == 0) {
        return NULL;
    }
    /* Prevent integer overflow on alignment */
    if (size > KERNEL_HEAP_MAX_BYTES) {
        return NULL;
    }
    size_t req = align_up16(size);

    for (int attempt = 0; attempt < 2; attempt++) {
        struct heap_block *cur = heap_head;
        while (cur) {
            if (cur->is_free && cur->magic == HEAP_MAGIC_FREE && cur->size >= req) {
                /* Split if remaining space fits another header + at least 16 bytes */
                if (cur->size >= req + sizeof(struct heap_block) + HEAP_ALIGN) {
                    uint8_t *split_addr = (uint8_t *)cur + sizeof(struct heap_block) + req;
                    struct heap_block *rem = (struct heap_block *)split_addr;

                    rem->magic = HEAP_MAGIC_FREE;
                    rem->size = cur->size - req - sizeof(struct heap_block);
                    rem->is_free = 1;
                    rem->reserved = 0;
                    rem->next = cur->next;
                    rem->prev = cur;
                    rem->guard = 0xDEADBEEFCAFEBABEULL;

                    if (cur->next) {
                        cur->next->prev = rem;
                    } else {
                        heap_tail = rem;
                    }
                    cur->next = rem;
                    cur->size = req;

                    stats.free_bytes -= sizeof(struct heap_block);
                }

                cur->is_free = 0;
                cur->magic = HEAP_MAGIC_ALLOC;
                stats.free_bytes -= cur->size;
                stats.used_bytes += cur->size;
                stats.alloc_count++;
                stats.active_allocs++;

                return (void *)((uint8_t *)cur + sizeof(struct heap_block));
            }
            cur = cur->next;
        }

        if (attempt == 0 && heap_grow(req) != 0) {
            return NULL;
        }
    }

    return NULL;
}

void *kzalloc(size_t size) {
    void *ptr = kmalloc(size);
    if (!ptr) {
        return NULL;
    }
    uint8_t *b = (uint8_t *)ptr;
    for (size_t i = 0; i < size; i++) {
        b[i] = 0;
    }
    return ptr;
}

int kfree(void *ptr) {
    if (!ptr) {
        return 0;
    }
    if (!heap_ready) {
        stats.invalid_frees++;
        return -1;
    }

    uint64_t addr = (uint64_t)ptr;
    if (addr < KERNEL_HEAP_BASE + sizeof(struct heap_block) || addr >= heap_mapped_end) {
        stats.invalid_frees++;
        return -1;
    }
    if ((addr & (HEAP_ALIGN - 1)) != 0) {
        stats.invalid_frees++;
        return -1;
    }

    struct heap_block *blk = (struct heap_block *)(addr - sizeof(struct heap_block));
    if (blk->magic != HEAP_MAGIC_ALLOC || blk->is_free != 0 ||
        blk->guard != 0xDEADBEEFCAFEBABEULL) {
        /* Rejects double-free and corrupted headers */
        stats.invalid_frees++;
        return -1;
    }

    blk->is_free = 1;
    blk->magic = HEAP_MAGIC_FREE;
    stats.used_bytes -= blk->size;
    stats.free_bytes += blk->size;
    stats.free_count++;
    stats.active_allocs--;

    /* Coalesce with next block if free */
    if (blk->next && blk->next->is_free && blk->next->magic == HEAP_MAGIC_FREE) {
        struct heap_block *nxt = blk->next;
        blk->size += sizeof(struct heap_block) + nxt->size;
        stats.free_bytes += sizeof(struct heap_block);
        blk->next = nxt->next;
        if (nxt->next) {
            nxt->next->prev = blk;
        } else {
            heap_tail = blk;
        }
        nxt->magic = 0;
    }

    /* Coalesce with previous block if free */
    if (blk->prev && blk->prev->is_free && blk->prev->magic == HEAP_MAGIC_FREE) {
        struct heap_block *prv = blk->prev;
        prv->size += sizeof(struct heap_block) + blk->size;
        stats.free_bytes += sizeof(struct heap_block);
        prv->next = blk->next;
        if (blk->next) {
            blk->next->prev = prv;
        } else {
            heap_tail = prv;
        }
        blk->magic = 0;
    }

    return 0;
}

void heap_get_stats(struct heap_stats *out) {
    if (!out) {
        return;
    }
    *out = stats;
}
