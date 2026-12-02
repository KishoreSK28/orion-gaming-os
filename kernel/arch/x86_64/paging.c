/* ORION x86_64 4-Level Paging (VMM) implementation */

#include "orion/arch/x86_64/paging.h"
#include "orion/mm/pmm.h"

#define MSR_IA32_EFER   0xC0000080U
#define EFER_NXE_BIT    (1ULL << 11)
#define CR0_WP_BIT      (1ULL << 16)

static uint64_t kernel_pml4_phys = 0;
static bool wp_enabled = false;
static bool nxe_enabled = false;
static bool vmm_ready = false;

static inline uint64_t read_cr0(void) {
    uint64_t val;
    __asm__ volatile ("mov %%cr0, %0" : "=r"(val));
    return val;
}

static inline void write_cr0(uint64_t val) {
    __asm__ volatile ("mov %0, %%cr0" : : "r"(val) : "memory");
}

static inline uint64_t read_cr3(void) {
    uint64_t val;
    __asm__ volatile ("mov %%cr3, %0" : "=r"(val));
    return val;
}

static inline uint64_t read_msr(uint32_t msr) {
    uint32_t lo = 0, hi = 0;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | (uint64_t)lo;
}

static inline void write_msr(uint32_t msr, uint64_t val) {
    uint32_t lo = (uint32_t)(val & 0xFFFFFFFFULL);
    uint32_t hi = (uint32_t)(val >> 32);
    __asm__ volatile ("wrmsr" : : "c"(msr), "a"(lo), "d"(hi) : "memory");
}

static inline void invlpg(uint64_t virt) {
    __asm__ volatile ("invlpg (%0)" : : "r"(virt) : "memory");
}

static inline bool cpu_supports_nx(void) {
    uint32_t eax = 0x80000000U, ebx = 0, ecx = 0, edx = 0;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (eax < 0x80000001U) {
        return false;
    }
    eax = 0x80000001U;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (edx & (1U << 20)) != 0;
}

static inline bool is_canonical(uint64_t virt) {
    uint64_t top = virt >> 47;
    return (top == 0ULL) || (top == 0x1FFFFULL);
}

static inline uint64_t *phys_to_table(uint64_t phys) {
    return (uint64_t *)pmm_phys_to_virt(phys & PTE_ADDR_MASK);
}

int vmm_init(void) {
    if (pmm_hhdm_offset() == 0) {
        return VMM_ERR_INVALID_ARG;
    }

    kernel_pml4_phys = read_cr3() & PTE_ADDR_MASK;
    if (kernel_pml4_phys == 0) {
        return VMM_ERR_INVALID_ARG;
    }

    /* Enable CR0.WP (Write Protect in Ring 0) */
    uint64_t cr0 = read_cr0();
    cr0 |= CR0_WP_BIT;
    write_cr0(cr0);
    wp_enabled = (read_cr0() & CR0_WP_BIT) != 0;

    /* Enable IA32_EFER.NXE if CPU supports NX */
    if (cpu_supports_nx()) {
        uint64_t efer = read_msr(MSR_IA32_EFER);
        efer |= EFER_NXE_BIT;
        write_msr(MSR_IA32_EFER, efer);
        nxe_enabled = (read_msr(MSR_IA32_EFER) & EFER_NXE_BIT) != 0;
    } else {
        nxe_enabled = false;
    }

    vmm_ready = true;
    return VMM_OK;
}

uint64_t vmm_kernel_pml4(void) {
    return kernel_pml4_phys;
}

bool vmm_is_wp_enabled(void) {
    return wp_enabled;
}

bool vmm_is_nxe_enabled(void) {
    return nxe_enabled;
}

static int get_or_alloc_next_table(uint64_t *table, uint64_t idx,
                                   uint64_t inter_flags,
                                   uint64_t **out_next) {
    uint64_t entry = table[idx];
    if (entry & PTE_PRESENT) {
        if (entry & PTE_PS) {
            return VMM_ERR_HUGE_PAGE;
        }
        /* Propagate USER bit upward if mapping a user page */
        if ((inter_flags & PTE_USER) && !(entry & PTE_USER)) {
            table[idx] = entry | PTE_USER;
        }
        *out_next = phys_to_table(entry);
        return VMM_OK;
    }

    uint64_t new_phys = pmm_alloc_page();
    if (new_phys == 0) {
        return VMM_ERR_OOM;
    }

    table[idx] = (new_phys & PTE_ADDR_MASK) | PTE_PRESENT | PTE_WRITABLE | inter_flags;
    *out_next = phys_to_table(new_phys);
    return VMM_OK;
}

int vmm_map_page(uint64_t pml4_phys, uint64_t virt, uint64_t phys, uint32_t flags) {
    if (!vmm_ready || pml4_phys == 0) {
        return VMM_ERR_INVALID_ARG;
    }
    /* Strict W^X enforcement: never map a page both writable and executable */
    if ((flags & VMM_FLAG_WRITE) && (flags & VMM_FLAG_EXEC)) {
        return VMM_ERR_WX_VIOLATION;
    }
    if ((virt & (PAGE_SIZE - 1)) != 0 || (phys & (PAGE_SIZE - 1)) != 0) {
        return VMM_ERR_BAD_ALIGN;
    }
    if (!is_canonical(virt)) {
        return VMM_ERR_NON_CANONICAL;
    }

    uint64_t pml4_idx = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_idx = (virt >> 30) & 0x1FFULL;
    uint64_t pd_idx   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_idx   = (virt >> 12) & 0x1FFULL;

    uint64_t inter_flags = (flags & VMM_FLAG_USER) ? PTE_USER : 0ULL;

    uint64_t *pml4 = phys_to_table(pml4_phys);
    uint64_t *pdpt = NULL;
    uint64_t *pd   = NULL;
    uint64_t *pt   = NULL;

    int rc = get_or_alloc_next_table(pml4, pml4_idx, inter_flags, &pdpt);
    if (rc != VMM_OK) {
        return rc;
    }
    rc = get_or_alloc_next_table(pdpt, pdpt_idx, inter_flags, &pd);
    if (rc != VMM_OK) {
        return rc;
    }
    rc = get_or_alloc_next_table(pd, pd_idx, inter_flags, &pt);
    if (rc != VMM_OK) {
        return rc;
    }

    uint64_t pte = (phys & PTE_ADDR_MASK) | PTE_PRESENT;
    if (flags & VMM_FLAG_WRITE) {
        pte |= PTE_WRITABLE;
    }
    if (flags & VMM_FLAG_USER) {
        pte |= PTE_USER;
    }
    if (flags & VMM_FLAG_NOCACHE) {
        pte |= PTE_PWT | PTE_PCD;
    }
    if (nxe_enabled && !(flags & VMM_FLAG_EXEC)) {
        pte |= PTE_NX;
    }

    pt[pt_idx] = pte;
    invlpg(virt);
    return VMM_OK;
}

int vmm_unmap_page(uint64_t pml4_phys, uint64_t virt, uint64_t *out_phys) {
    if (!vmm_ready || pml4_phys == 0) {
        return VMM_ERR_INVALID_ARG;
    }
    if ((virt & (PAGE_SIZE - 1)) != 0) {
        return VMM_ERR_BAD_ALIGN;
    }
    if (!is_canonical(virt)) {
        return VMM_ERR_NON_CANONICAL;
    }

    uint64_t pml4_idx = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_idx = (virt >> 30) & 0x1FFULL;
    uint64_t pd_idx   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_idx   = (virt >> 12) & 0x1FFULL;

    uint64_t *pml4 = phys_to_table(pml4_phys);
    if (!(pml4[pml4_idx] & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }

    uint64_t *pdpt = phys_to_table(pml4[pml4_idx]);
    if (!(pdpt[pdpt_idx] & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }
    if (pdpt[pdpt_idx] & PTE_PS) {
        return VMM_ERR_HUGE_PAGE;
    }

    uint64_t *pd = phys_to_table(pdpt[pdpt_idx]);
    if (!(pd[pd_idx] & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }
    if (pd[pd_idx] & PTE_PS) {
        return VMM_ERR_HUGE_PAGE;
    }

    uint64_t *pt = phys_to_table(pd[pd_idx]);
    if (!(pt[pt_idx] & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }

    if (out_phys) {
        *out_phys = pt[pt_idx] & PTE_ADDR_MASK;
    }
    pt[pt_idx] = 0ULL;
    invlpg(virt);
    return VMM_OK;
}

int vmm_virt_to_phys(uint64_t pml4_phys, uint64_t virt, uint64_t *out_phys) {
    if (!vmm_ready || pml4_phys == 0 || !out_phys) {
        return VMM_ERR_INVALID_ARG;
    }
    if (!is_canonical(virt)) {
        return VMM_ERR_NON_CANONICAL;
    }

    uint64_t pml4_idx = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_idx = (virt >> 30) & 0x1FFULL;
    uint64_t pd_idx   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_idx   = (virt >> 12) & 0x1FFULL;

    uint64_t *pml4 = phys_to_table(pml4_phys);
    if (!(pml4[pml4_idx] & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }

    uint64_t *pdpt = phys_to_table(pml4[pml4_idx]);
    uint64_t pdpte = pdpt[pdpt_idx];
    if (!(pdpte & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }
    if (pdpte & PTE_PS) {
        /* 1 GiB page */
        *out_phys = (pdpte & 0x000FFFFFC0000000ULL) | (virt & 0x3FFFFFFFULL);
        return VMM_OK;
    }

    uint64_t *pd = phys_to_table(pdpte);
    uint64_t pde = pd[pd_idx];
    if (!(pde & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }
    if (pde & PTE_PS) {
        /* 2 MiB page */
        *out_phys = (pde & 0x000FFFFFFFE00000ULL) | (virt & 0x1FFFFFULL);
        return VMM_OK;
    }

    uint64_t *pt = phys_to_table(pde);
    uint64_t pte = pt[pt_idx];
    if (!(pte & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }

    *out_phys = (pte & PTE_ADDR_MASK) | (virt & 0xFFFULL);
    return VMM_OK;
}

int vmm_get_pte(uint64_t pml4_phys, uint64_t virt, uint64_t *out_pte) {
    if (!vmm_ready || pml4_phys == 0 || !out_pte) {
        return VMM_ERR_INVALID_ARG;
    }
    if ((virt & (PAGE_SIZE - 1)) != 0) {
        return VMM_ERR_BAD_ALIGN;
    }
    if (!is_canonical(virt)) {
        return VMM_ERR_NON_CANONICAL;
    }

    uint64_t pml4_idx = (virt >> 39) & 0x1FFULL;
    uint64_t pdpt_idx = (virt >> 30) & 0x1FFULL;
    uint64_t pd_idx   = (virt >> 21) & 0x1FFULL;
    uint64_t pt_idx   = (virt >> 12) & 0x1FFULL;

    uint64_t *pml4 = phys_to_table(pml4_phys);
    if (!(pml4[pml4_idx] & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }
    uint64_t *pdpt = phys_to_table(pml4[pml4_idx]);
    if (!(pdpt[pdpt_idx] & PTE_PRESENT) || (pdpt[pdpt_idx] & PTE_PS)) {
        return VMM_ERR_NOT_MAPPED;
    }
    uint64_t *pd = phys_to_table(pdpt[pdpt_idx]);
    if (!(pd[pd_idx] & PTE_PRESENT) || (pd[pd_idx] & PTE_PS)) {
        return VMM_ERR_NOT_MAPPED;
    }
    uint64_t *pt = phys_to_table(pd[pd_idx]);
    if (!(pt[pt_idx] & PTE_PRESENT)) {
        return VMM_ERR_NOT_MAPPED;
    }

    *out_pte = pt[pt_idx];
    return VMM_OK;
}

uint64_t vmm_create_user_pml4(void) {
    if (!vmm_ready || kernel_pml4_phys == 0) {
        return 0;
    }

    uint64_t new_phys = pmm_alloc_page();
    if (new_phys == 0) {
        return 0;
    }

    uint64_t *dst = phys_to_table(new_phys);
    uint64_t *src = phys_to_table(kernel_pml4_phys);

    /* Lower half [0..255] is already zeroed by pmm_alloc_page();
     * Clone only upper-half kernel mappings [256..511].
     */
    for (uint64_t i = 256; i < 512; i++) {
        dst[i] = src[i];
    }

    return new_phys;
}

void vmm_destroy_user_pml4(uint64_t pml4_phys) {
    if (!vmm_ready || pml4_phys == 0 || pml4_phys == kernel_pml4_phys) {
        return;
    }

    uint64_t *pml4 = phys_to_table(pml4_phys);

    /* Free ONLY lower-half user entries [0..255] */
    for (uint64_t i4 = 0; i4 < 256; i4++) {
        if (!(pml4[i4] & PTE_PRESENT)) continue;
        uint64_t pdpt_phys = pml4[i4] & PTE_ADDR_MASK;
        uint64_t *pdpt = phys_to_table(pdpt_phys);

        for (uint64_t i3 = 0; i3 < 512; i3++) {
            if (!(pdpt[i3] & PTE_PRESENT) || (pdpt[i3] & PTE_PS)) continue;
            uint64_t pd_phys = pdpt[i3] & PTE_ADDR_MASK;
            uint64_t *pd = phys_to_table(pd_phys);

            for (uint64_t i2 = 0; i2 < 512; i2++) {
                if (!(pd[i2] & PTE_PRESENT) || (pd[i2] & PTE_PS)) continue;
                uint64_t pt_phys = pd[i2] & PTE_ADDR_MASK;
                uint64_t *pt = phys_to_table(pt_phys);

                for (uint64_t i1 = 0; i1 < 512; i1++) {
                    if (pt[i1] & PTE_PRESENT) {
                        pmm_free_page(pt[i1] & PTE_ADDR_MASK);
                    }
                }
                pmm_free_page(pt_phys);
            }
            pmm_free_page(pd_phys);
        }
        pmm_free_page(pdpt_phys);
    }

    pmm_free_page(pml4_phys);
}

void vmm_switch_pml4(uint64_t pml4_phys) {
    if (pml4_phys == 0) {
        return;
    }
    __asm__ volatile ("mov %0, %%cr3" : : "r"(pml4_phys & PTE_ADDR_MASK) : "memory");
}
