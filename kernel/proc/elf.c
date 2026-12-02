/* ORION Static ELF64 Loader implementation */

#include "orion/proc/elf.h"
#include "orion/arch/x86_64/paging.h"
#include "orion/mm/pmm.h"
#include "orion/sys/syscall.h"

#define EI_MAG0        0
#define EI_MAG1        1
#define EI_MAG2        2
#define EI_MAG3        3
#define EI_CLASS       4
#define EI_DATA        5

#define ELFCLASS64     2
#define ELFDATA2LSB    1
#define ET_EXEC        2
#define EM_X86_64      62
#define PT_LOAD        1

#define PF_X           (1U << 0)
#define PF_W           (1U << 1)
#define PF_R           (1U << 2)

struct __attribute__((packed)) elf64_ehdr {
    uint8_t  e_ident[16];
    uint16_t e_type;
    uint16_t e_machine;
    uint32_t e_version;
    uint64_t e_entry;
    uint64_t e_phoff;
    uint64_t e_shoff;
    uint32_t e_flags;
    uint16_t e_ehsize;
    uint16_t e_phentsize;
    uint16_t e_phnum;
    uint16_t e_shentsize;
    uint16_t e_shnum;
    uint16_t e_shstrndx;
};

struct __attribute__((packed)) elf64_phdr {
    uint32_t p_type;
    uint32_t p_flags;
    uint64_t p_offset;
    uint64_t p_vaddr;
    uint64_t p_paddr;
    uint64_t p_filesz;
    uint64_t p_memsz;
    uint64_t p_align;
};

int elf64_load_user(const uint8_t *elf_data, size_t elf_size,
                    struct elf_load_result *out) {
    if (!elf_data || !out || elf_size < sizeof(struct elf64_ehdr)) {
        return ELF_ERR_INVALID;
    }

    const struct elf64_ehdr *eh = (const struct elf64_ehdr *)elf_data;

    /* Validate ELF64 x86_64 little-endian static executable header */
    if (eh->e_ident[EI_MAG0] != 0x7F ||
        eh->e_ident[EI_MAG1] != 'E'  ||
        eh->e_ident[EI_MAG2] != 'L'  ||
        eh->e_ident[EI_MAG3] != 'F') {
        return ELF_ERR_INVALID;
    }
    if (eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_ident[EI_DATA]  != ELFDATA2LSB ||
        eh->e_machine         != EM_X86_64   ||
        eh->e_type            != ET_EXEC) {
        return ELF_ERR_UNSUPPORTED;
    }
    if (eh->e_entry == 0 || eh->e_entry >= USER_ADDR_LIMIT) {
        return ELF_ERR_BOUNDS;
    }
    if (eh->e_phentsize != sizeof(struct elf64_phdr) || eh->e_phnum == 0) {
        return ELF_ERR_INVALID;
    }
    uint64_t ph_table_bytes = (uint64_t)eh->e_phnum * (uint64_t)eh->e_phentsize;
    if (eh->e_phoff > elf_size || ph_table_bytes > (uint64_t)elf_size - eh->e_phoff) {
        return ELF_ERR_BOUNDS;
    }

    uint64_t pml4 = vmm_create_user_pml4();
    if (pml4 == 0) {
        return ELF_ERR_OOM;
    }

    const struct elf64_phdr *phdrs =
        (const struct elf64_phdr *)(elf_data + eh->e_phoff);
    bool loaded_any = false;

    for (uint16_t i = 0; i < eh->e_phnum; i++) {
        const struct elf64_phdr *ph = &phdrs[i];
        if (ph->p_type != PT_LOAD || ph->p_memsz == 0) {
            continue;
        }

        /* Reject upper-half overlap, overflow, or invalid file bounds */
        if (ph->p_vaddr >= USER_ADDR_LIMIT ||
            ph->p_memsz > USER_ADDR_LIMIT - ph->p_vaddr ||
            ph->p_filesz > ph->p_memsz ||
            ph->p_offset > (uint64_t)elf_size ||
            ph->p_filesz > (uint64_t)elf_size - ph->p_offset) {
            vmm_destroy_user_pml4(pml4);
            return ELF_ERR_BOUNDS;
        }

        /* Reject overlap with reserved user stack / guard region */
        if (ph->p_vaddr + ph->p_memsz > ELF_USER_STACK_GUARD) {
            vmm_destroy_user_pml4(pml4);
            return ELF_ERR_BOUNDS;
        }

        /* Strict W^X enforcement */
        if ((ph->p_flags & PF_W) && (ph->p_flags & PF_X)) {
            vmm_destroy_user_pml4(pml4);
            return ELF_ERR_WX;
        }

        uint32_t vmm_flags = VMM_FLAG_USER;
        if (ph->p_flags & PF_W) {
            vmm_flags |= VMM_FLAG_WRITE;
        }
        if (ph->p_flags & PF_X) {
            vmm_flags |= VMM_FLAG_EXEC;
        }

        uint64_t seg_start = ph->p_vaddr;
        uint64_t seg_file_end = ph->p_vaddr + ph->p_filesz;
        uint64_t seg_mem_end  = ph->p_vaddr + ph->p_memsz;

        uint64_t page_start = seg_start & ~(PAGE_SIZE - 1ULL);
        uint64_t page_end   = (seg_mem_end + PAGE_SIZE - 1ULL) & ~(PAGE_SIZE - 1ULL);

        for (uint64_t va = page_start; va < page_end; va += PAGE_SIZE) {
            uint64_t phys = pmm_alloc_page(); /* Zeroed: BSS is automatically zero */
            if (phys == 0) {
                vmm_destroy_user_pml4(pml4);
                return ELF_ERR_OOM;
            }

            /* Copy any portion of this page covered by [seg_start, seg_file_end) */
            uint64_t copy_start = (va > seg_start) ? va : seg_start;
            uint64_t page_limit = va + PAGE_SIZE;
            uint64_t copy_end   = (page_limit < seg_file_end) ? page_limit : seg_file_end;

            if (copy_start < copy_end) {
                uint64_t page_off = copy_start - va;
                uint64_t file_off = ph->p_offset + (copy_start - seg_start);
                uint64_t copy_len = copy_end - copy_start;

                uint8_t *dst = (uint8_t *)pmm_phys_to_virt(phys) + page_off;
                const uint8_t *src = elf_data + file_off;
                for (uint64_t b = 0; b < copy_len; b++) {
                    dst[b] = src[b];
                }
            }

            if (vmm_map_page(pml4, va, phys, vmm_flags) != VMM_OK) {
                pmm_free_page(phys);
                vmm_destroy_user_pml4(pml4);
                return ELF_ERR_OOM;
            }
        }

        loaded_any = true;
    }

    if (!loaded_any) {
        vmm_destroy_user_pml4(pml4);
        return ELF_ERR_INVALID;
    }

    /* Map 16 KiB Ring 3 user stack (RW + NX + USER); ELF_USER_STACK_GUARD stays unmapped */
    for (uint64_t i = 0; i < ELF_USER_STACK_PAGES; i++) {
        uint64_t va = ELF_USER_STACK_BASE + i * PAGE_SIZE;
        uint64_t phys = pmm_alloc_page();
        if (phys == 0) {
            vmm_destroy_user_pml4(pml4);
            return ELF_ERR_OOM;
        }
        if (vmm_map_page(pml4, va, phys, VMM_FLAG_USER | VMM_FLAG_WRITE) != VMM_OK) {
            pmm_free_page(phys);
            vmm_destroy_user_pml4(pml4);
            return ELF_ERR_OOM;
        }
    }

    out->pml4_phys = pml4;
    out->entry_rip = eh->e_entry;
    out->user_rsp  = ELF_USER_STACK_TOP;
    return ELF_OK;
}
