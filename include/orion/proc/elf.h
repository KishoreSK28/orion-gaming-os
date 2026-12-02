/* ORION Static ELF64 Loader (x86_64 User Space)
 *
 * Validates ELF64 headers, maps PT_LOAD segments into an isolated per-process
 * lower-half PML4 with strict W^X enforcement, zeros BSS, and allocates a
 * 16 KiB Ring 3 user stack with an unmapped guard page below it.
 */

#ifndef ORION_PROC_ELF_H
#define ORION_PROC_ELF_H

#include "orion/types.h"

#define ELF_USER_STACK_GUARD  0x00007FFFFFFFB000ULL
#define ELF_USER_STACK_BASE   0x00007FFFFFFFC000ULL
#define ELF_USER_STACK_PAGES  4ULL                  /* 16 KiB */
#define ELF_USER_STACK_TOP    0x00007FFFFFFFFFF0ULL /* 16-byte aligned */

#define ELF_OK                0
#define ELF_ERR_INVALID      -1
#define ELF_ERR_UNSUPPORTED  -2
#define ELF_ERR_BOUNDS       -3
#define ELF_ERR_WX           -4
#define ELF_ERR_OOM          -5

struct elf_load_result {
    uint64_t pml4_phys;
    uint64_t entry_rip;
    uint64_t user_rsp;
};

/* Parse and load a static ELF64 image into a fresh isolated user PML4.
 * On error, frees all allocated physical frames and returns negative code.
 */
int elf64_load_user(const uint8_t *elf_data, size_t elf_size,
                    struct elf_load_result *out);

#endif /* ORION_PROC_ELF_H */
