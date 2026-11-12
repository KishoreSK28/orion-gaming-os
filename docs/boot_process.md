# ORION Boot Process (UEFI + Limine)

## Overview

ORION boots via UEFI using the Limine bootloader. This document describes
the boot flow from power-on to kernel main (kmain).

## Boot sequence

1. **Firmware**: QEMU OVMF (UEFI) starts, initializes hardware, enters UEFI
   boot manager.
2. **Limine**: UEFI loads Limine from the EFI System Partition (FAT32).
   Limine reads `limine.cfg`, presents a boot menu (timeout configurable).
3. **Kernel load**: Limine loads `kernel.elf` (ELF64) into memory, sets up
   the CPU in 64-bit long mode, and establishes an initial identity-mapped
   page table.
4. **Limine request protocol**: Limine scans the ELF section `.limine_req`
   for the `limine_entry_point` structure. It validates the magic
   (`0xc7b1dd30df4c4b88`) and revision, walks the `requests` array, and
   fills in each request's `response` pointer with a pointer to the
   corresponding response structure (framebuffer, memory map, RSDP, etc.).
5. **Handoff**: Limine jumps to the kernel entry point (`_start`) with:
   - CPU in 64-bit long mode
   - RDI = pointer to the `limine_entry_point` structure
   - A valid stack
   - Identity-mapped memory
6. **Kernel entry** (`kernel/arch/x86_64/boot.asm`):
   - Sets up the stack pointer (`__stack_top` from linker script)
   - Clears direction flag (`cld`)
   - Calls `kmain(limine_info)` with RDI still holding the boot-info pointer
7. **kmain** (`kernel/main.c`):
   - Initializes serial output (COM1)
   - Prints "ORION kernel loaded"
   - Initializes framebuffer if Limine reported one
   - Halts (cli/hlt loop)

## Limine request/response structures

The kernel declares requests in `.limine_req` (see `boot.asm`):

| Request | ID | Purpose |
|---------|-----|---------|
| Framebuffer | 1 | Video mode / linear framebuffer info |
| Memory map | 3 | System RAM map from UEFI |
| RSDP | 6 | ACPI Root System Description Pointer |

Limine fills the `response` pointer of each request. The kernel reads these
after boot.

## Memory mapping during boot

- Phase 1: Identity-mapped by Limine. Kernel runs at its linked high-half
  address (`0xFFFFFFFF80000000`) via Limine's temporary mapping.
- Phase 2: Kernel installs its own 4-level page table and switches to it.

## Files

- `config/limine.cfg` — Limine boot menu configuration
- `config/linker.ld` — Kernel linker script (high-half)
- `kernel/arch/x86_64/boot.asm` — Limine entry point + request table
- `include/orion/limine.h` — Limine protocol structures
- `kernel/main.c` — kmain, serial init, framebuffer init

## QEMU invocation

```
qemu-system-x86_64 -machine q35 -cpu host -m 2G \
  -bios /usr/share/ovmf/OVMF.fd \
  -cdrom iso/orion.iso -boot once=d \
  -serial stdio -vga std -no-reboot
```

No host bootloader, partition, or physical disk is ever modified.
