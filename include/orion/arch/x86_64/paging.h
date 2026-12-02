/* ORION x86_64 4-Level Paging (VMM)
 *
 * Manages PML4 -> PDPT -> PD -> PT page tables using the HHDM direct map.
 * Enforces:
 *   - CR0.WP (Write Protect in Ring 0)
 *   - IA32_EFER.NXE (No-Execute page protection)
 *   - W^X (Write XOR Execute): rejects simultaneous WRITE + EXEC mappings
 *   - NX by default on all non-executable mappings
 */

#ifndef ORION_ARCH_X86_64_PAGING_H
#define ORION_ARCH_X86_64_PAGING_H

#include "orion/types.h"

/* Page table entry flags (hardware bits) */
#define PTE_PRESENT     (1ULL << 0)
#define PTE_WRITABLE    (1ULL << 1)
#define PTE_USER        (1ULL << 2)
#define PTE_PWT         (1ULL << 3)
#define PTE_PCD         (1ULL << 4)
#define PTE_ACCESSED    (1ULL << 5)
#define PTE_DIRTY       (1ULL << 6)
#define PTE_PS          (1ULL << 7)
#define PTE_GLOBAL      (1ULL << 8)
#define PTE_NX          (1ULL << 63)
#define PTE_ADDR_MASK   0x000FFFFFFFFFF000ULL

/* High-level mapping flags */
#define VMM_FLAG_READ     0U          /* Readable is implicit when present */
#define VMM_FLAG_WRITE    (1U << 0)   /* Writable (mutually exclusive with EXEC) */
#define VMM_FLAG_EXEC     (1U << 1)   /* Executable (mutually exclusive with WRITE) */
#define VMM_FLAG_USER     (1U << 2)   /* User-accessible (Ring 3) */
#define VMM_FLAG_NOCACHE  (1U << 3)   /* Disable caching (MMIO) */

/* Return codes */
#define VMM_OK                  0
#define VMM_ERR_WX_VIOLATION   -1
#define VMM_ERR_BAD_ALIGN      -2
#define VMM_ERR_NON_CANONICAL  -3
#define VMM_ERR_HUGE_PAGE      -4
#define VMM_ERR_NOT_MAPPED     -5
#define VMM_ERR_OOM            -6
#define VMM_ERR_INVALID_ARG    -7

/* Initialize VMM: capture active CR3 PML4, enable CR0.WP and EFER.NXE.
 * Requires pmm_init() to have succeeded first.
 */
int vmm_init(void);

/* Return physical address of the kernel's active PML4 table. */
uint64_t vmm_kernel_pml4(void);

/* Security feature status queries. */
bool vmm_is_wp_enabled(void);
bool vmm_is_nxe_enabled(void);

/* Map a 4 KiB virtual page to a 4 KiB physical frame.
 * Enforces W^X and sets NX on all non-executable pages.
 */
int vmm_map_page(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint32_t flags);

/* Unmap a 4 KiB virtual page and invalidate its TLB entry.
 * If out_phys != NULL, stores the previously mapped physical address.
 */
int vmm_unmap_page(uint64_t pml4_phys, uint64_t virt, uint64_t *out_phys);

/* Translate a virtual address to its mapped physical address.
 * Handles 4 KiB, 2 MiB, and 1 GiB pages.
 */
int vmm_virt_to_phys(uint64_t pml4_phys, uint64_t virt, uint64_t *out_phys);

/* Query raw leaf PTE flags for a 4 KiB virtual page (for auditing/testing). */
int vmm_get_pte(uint64_t pml4_phys, uint64_t virt, uint64_t *out_pte);

/* Create an isolated per-process PML4: clones kernel upper-half [256..511],
 * leaves user lower-half [0..255] completely empty. Returns physical address or 0.
 */
uint64_t vmm_create_user_pml4(void);

/* Recursively free all user-half [0..255] page tables and leaf frames,
 * then free the PML4 itself. Never touches kernel upper-half [256..511].
 */
void vmm_destroy_user_pml4(uint64_t pml4_phys);

/* Load CR3 with a new PML4 physical address. */
void vmm_switch_pml4(uint64_t pml4_phys);

#endif /* ORION_ARCH_X86_64_PAGING_H */
