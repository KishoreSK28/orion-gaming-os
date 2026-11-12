# ORION Agent Instructions

ORION is a from-scratch x86_64 operating system for accessible, user-controlled
PC gaming. Work incrementally, one phase at a time. Do not implement
future-phase features prematurely.

## Core Philosophy (see docs/philosophy.md)

- User freedom and control. Affordable gaming. Hardware accessibility.
- Open game distribution (Steam, GOG, Epic, itch.io, DRM-free, indie).
- Performance-oriented design. Privacy by default. Security by design.
- ORION must not force purchases through an ORION-exclusive store.
- No DRM circumvention. No piracy. No silent monitoring of game libraries.

## Security Philosophy (see docs/security/)

Balanced security: strong OS security while preserving gaming performance,
hardware compatibility, and user freedom.

- Ring 0 / Ring 3 separation. NX. W^X. CR0.WP. SMEP/SMAP where supported.
- ASLR/KASLR. Guard pages. Safe exception handling. Strict syscall validation.
- Process isolation. Capability-based permissions. Least-privilege execution.
- Game sandbox: games get only the permissions they need.
- No unrestricted kernel access for games. IOMMU DMA protection where supported.
- UEFI Secure Boot. Signed kernel/components/updates. Atomic updates.
- No hidden telemetry. No unauthorized game-library collection.

## Feature Status Classification

Every feature is classified as: **Planned** | **In development** | **Implemented** | **Tested** | **Independently audited**

## Current Phase: Phase 1 — Minimal Bootable Kernel ✅ COMPLETE

Goal: Boot via Limine + UEFI under QEMU, print "ORION kernel loaded" to
serial, initialize framebuffer if available, halt cleanly.

**VERIFIED:** Kernel boots via Limine + UEFI under QEMU, prints
"ORION kernel loaded" to serial console. No framebuffer reported by Limine
(expected for headless QEMU). Kernel halts cleanly.

Tag: `phase1-boot`


## Key Constraints

- Freestanding C and x86_64 assembly only
- Compiler flags: `-std=gnu11 -ffreestanding -fno-stack-protector -mno-red-zone`
- High-half kernel at `0xFFFFFFFF80000000`
- Arch-specific code under `kernel/arch/x86_64/`
- Follow the official Limine boot protocol (request/response structures)
- QEMU + OVMF only; never modify host bootloader, partitions, or physical disks
- Statically link components initially (modular monolithic architecture)
- Do not modify existing kernel source files without approval
- Do not start implementing the entire security architecture (documentation only for now)

## Boot Protocol

Limine loads `kernel.elf` and passes a boot-info structure. The kernel entry
point (`kernel/arch/x86_64/boot.asm`) must:
1. Parse the Limine boot info (memory map, framebuffer, RSDP, modules)
2. Set up a minimal GDT/IDT if needed
3. Jump to `kmain` in `kernel/main.c`

## Build Commands

- `make` — build kernel and ISO
- `./run.sh` — boot in QEMU (UEFI/OVMF)
- `./debug.sh` — boot with GDB
- `./tools/build-cross.sh` — build x86_64-elf cross-compiler (pinned: binutils 2.44, gcc 14.2.0)

## Testing

Serial output is the primary debugging interface. Verify "ORION kernel loaded"
appears in QEMU serial output before considering Phase 1 complete.

## Do Not

- Do not implement paging, scheduler, syscalls, or filesystem drivers in Phase 1
- Do not modify the host system's bootloader or disk partitions
- Do not commit cross-compiler binaries or Limine binaries to git (use .gitignore)
- Do not claim planned features are implemented
- Do not introduce unnecessary complexity
- Do not sacrifice security for compatibility without documenting the risk
- Do not sacrifice gaming performance without measuring the impact
- Do not invent cryptographic algorithms
- Wait for approval before making security-sensitive source-code changes

## Documentation

- `docs/philosophy.md` — Core philosophy and principles
- `docs/security/architecture.md` — Security architecture
- `docs/security/threat-model.md` — Threat model and mitigations
- `docs/security/implementation-roadmap.md` — Security roadmap by phase
- `docs/gaming/distribution-strategy.md` — Game distribution strategy
- `docs/gaming/game-sandbox.md` — Game sandbox design
- `docs/gaming/game-hub.md` — Game Hub design
- `docs/architecture.md` — Technical architecture
- `docs/boot_process.md` — Boot process (UEFI + Limine)
