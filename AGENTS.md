# ORION Agent Instructions

This is a from-scratch x86_64 operating system project. Work incrementally,
one phase at a time. Do not implement future-phase features prematurely.

## Current phase: Phase 1 — Minimal bootable kernel

Goal: Boot via Limine + UEFI under QEMU, print "ORION kernel loaded" to
serial, initialize framebuffer if available, halt cleanly.

## Key constraints

- Freestanding C and x86_64 assembly only
- Compiler flags: `-ffreestanding -fno-stack-protector -mno-red-zone`
- High-half kernel at `0xFFFFFFFF80000000`
- Arch-specific code under `kernel/arch/x86_64/`
- Follow the official Limine boot protocol (request/response structures)
- QEMU + OVMF only; never modify host bootloader, partitions, or physical disks
- Statically link components initially (modular monolithic architecture)

## Boot protocol

Limine loads `kernel.elf` and passes a boot-info structure. The kernel entry
point (`kernel/arch/x86_64/boot.asm`) must:
1. Parse the Limine boot info (memory map, framebuffer, RSDP, modules)
2. Set up a minimal GDT/IDT if needed
3. Jump to `kmain` in `kernel/main.c`

## Build commands

- `make` — build kernel and ISO
- `./run.sh` — boot in QEMU (UEFI/OVMF)
- `./debug.sh` — boot with GDB

## Testing

Serial output is the primary debugging interface. Verify "ORION kernel loaded"
appears in QEMU serial output before considering Phase 1 complete.

## Do not

- Do not implement paging, scheduler, syscalls, or filesystem drivers in Phase 1
- Do not modify the host system's bootloader or disk partitions
- Do not commit cross-compiler binaries or Limine binaries to git (use .gitignore)