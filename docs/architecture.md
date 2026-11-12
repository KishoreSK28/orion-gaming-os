# ORION Architecture

## Overview

ORION is a modular monolithic x86_64 operating system. Initially all kernel
components are statically linked into a single ELF binary loaded by Limine.
Later phases may introduce loadable kernel modules.

## Boot process (UEFI + Limine)

1. QEMU OVMF firmware starts and provides UEFI services.
2. Limine is loaded from the EFI System Partition (FAT32).
3. Limine reads `config/limine.cfg`, loads `kernel.elf` plus any modules,
   switches the CPU to 64-bit long mode, and sets up an initial identity-mapped
   page table.
4. Limine passes a pointer to its boot-info structure (request/response
   protocol) to the kernel entry point.
5. Kernel entry (`kernel/arch/x86_64/boot.asm`) receives the boot-info pointer,
   performs minimal architectural initialization, and jumps to `kmain`.
6. `kmain` (`kernel/main.c`) initializes serial output, framebuffer (if
   available), prints the boot banner, and halts.

## Memory map

The kernel is a high-half kernel linked at `0xFFFFFFFF80000000`. The linker
script (`config/linker.ld`) places code and data in this upper region.

Limine provides an initial identity mapping so the kernel can boot before it
sets up its own page tables. In Phase 1, the kernel relies on Limine's mapping
and does not install its own paging structures (deferred to Phase 2).

### Page-table assumptions (documented)

- Phase 1: Limine sets up identity mapping; kernel uses it as-is.
- Phase 2: Kernel will install a 4-level x86_64 page table (PML4 -> PDPT ->
  PD -> PT) with 4 KiB pages, high-half kernel, user-space page tables later.
- No red zone: `-mno-red-zone` is required because interrupts may clobber the
  128-byte red zone below the stack pointer.

## Interrupts (Phase 1 placeholder)

Phase 1 does not install a full IDT. A minimal GDT is set up in assembly so
that far jumps/calls work correctly. Full IDT, ISR stubs, and exception
handling are deferred to Phase 3.

## Devices (Phase 1)

- **Serial (COM1):** Primary debugging output. Initialized early in `kmain`.
- **Framebuffer:** If Limine reports a framebuffer address, it is mapped and
  initialized for text output. Secondary to serial.
- **Keyboard/mouse/storage/GPU:** Deferred to later phases.

## Code organization

- `kernel/arch/x86_64/` — all x86_64-specific code (boot.asm, GDT, IDT,
  paging, timer, APIC). No other directory contains arch-specific code.
- `kernel/drivers/` — device drivers (serial, framebuffer, ...).
- `kernel/mm/` — memory management (Phase 2+).
- `kernel/proc/` — processes and scheduling (Phase 4+).
- `kernel/fs/` — filesystems (Phase 5+).
- `kernel/lib/` — freestanding C library (string, printf, ...).
- `include/` — public headers shared between kernel and (later) userspace.

## Toolchain

- Cross-compiler: `x86_64-elf-gcc`, `x86_64-elf-ld`, `x86_64-elf-as`, `nasm`
- No libc; freestanding only
- Pinned versions via `tools/build-cross.sh`
- Bootloader: Limine (pinned version)