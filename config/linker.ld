/* ORION linker script — high-half kernel at 0xFFFFFFFF80000000
 *
 * The kernel is linked to run at the high-half address. Limine loads the
 * ELF and maps it appropriately (identity mapping in Phase 1, then the
 * kernel installs its own paging in Phase 2).
 *
 * Memory ownership:
 *  - .text, .rodata: read-only, executable code and constants
 *  - .data: initialized global/static variables
 *  - .bss: zero-initialized global/static variables
 *  - .stack: kernel stack (set up in boot.asm)
 *
 * Page-table assumptions (Phase 1):
 *  - Limine provides identity mapping; kernel runs at high-half via that
 *    mapping. No custom page tables installed yet.
 */

OUTPUT_FORMAT("elf64-x86-64", "elf64-x86-64", "elf64-x86-64")
OUTPUT_ARCH(i386:x86-64)

ENTRY(_start)

/* High-half base */
HIGH_HALF = 0xFFFFFFFF80000000;

SECTIONS
{
    /* Kernel starts at high-half + 2MiB alignment */
    . = HIGH_HALF + 0x200000;

    /* Limine request section — markers + request entries */
    .limine_req START_ALIGN(0x1000) :
    {
        __limine_requests_start = .;
        *(.limine_req)
        __limine_requests_end = .;
    }

    .text START_ALIGN(0x1000) :
    {
        *(.text)
        *(.text.*)
        *(.asm.text)
    }

    .rodata START_ALIGN(0x1000) :
    {
        *(.rodata)
        *(.rodata.*)
    }

    .data START_ALIGN(0x1000) :
    {
        *(.data)
        *(.data.*)
    }

    .bss START_ALIGN(0x1000) :
    {
        *(.bss)
        *(.bss.*)
        *(COMMON)
    }

    /* Stack: 8 KiB, aligned to 16 bytes */
    .stack START_ALIGN(0x1000) :
    {
        . = ALIGN(16);
        __stack_bottom = .;
        . = . + 8192;
        __stack_top = .;
    }

    /DISCARD/ :
    {
        *(.comment)
        *(.note*)
        *(.eh_frame*)
        *(.gcc_except_table*)
    }
}

/* Symbols for assembly */
PROVIDE(__kernel_start = HIGH_HALF + 0x200000);
PROVIDE(__kernel_end = .);
PROVIDE(__stack_size = 8192);
