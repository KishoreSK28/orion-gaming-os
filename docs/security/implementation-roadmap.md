# ORION Security Implementation Roadmap

Security features are introduced incrementally, one phase at a time. Each feature
is classified as: **Planned**, **In development**, **Implemented**, **Tested**, or
**Independently audited**.

## Phase 1 — Minimal Bootable Kernel (current)

| Feature | Status | Notes |
|---------|--------|-------|
| High-half kernel at 0xFFFFFFFF80000000 | Implemented | Linked via config/linker.ld |
| Freestanding C + assembly | Implemented | -ffreestanding, -fno-stack-protector, -mno-red-zone |
| Limine UEFI boot protocol | Implemented | Request/response structures in boot.asm |
| Serial console output | Implemented | COM1 UART driver |
| Framebuffer output | Implemented | If Limine reports one |
| Ring 0 / Ring 3 separation | Planned | No user processes yet |
| Paging / virtual memory | Planned | Phase 2 |
| IDT / exception handling | Planned | Phase 3 |
| NX / W^X memory policy | Planned | Phase 2+ |
| SMEP / SMAP | Planned | Phase 3+ |
| Secure Boot | Planned | Later phases |

## Phase 2 — Memory Management

| Feature | Status | Notes |
|---------|--------|-------|
| Physical page allocator | Planned | Bitmap/buddy allocator from memory map |
| 4-level paging (PML4→PDPT→PD→PT) | Planned | High-half kernel, user-space page tables |
| kmalloc/kfree heap | Planned | Kernel heap allocator |
| NX protection | Planned | NX bit on data pages |
| W^X policy | Planned | Code pages RX, data pages RW |
| CR0.WP enforcement | Planned | Read-only kernel data after boot |
| Guard pages | Planned | Around stacks and sensitive allocations |
| ASLR / KASLR | Planned | Randomize kernel and user mappings |

## Phase 3 — Interrupts, Devices, Syscalls

| Feature | Status | Notes |
|---------|--------|-------|
| GDT / IDT setup | Planned | Full interrupt descriptor table |
| ISR stubs | Planned | Exception and interrupt handlers |
| Timer (PIT/HPET) | Planned | Timekeeping |
| Keyboard / mouse | Planned | PS/2 or USB HID |
| Serial driver | Implemented | COM1 (Phase 1) |
| Framebuffer driver | Implemented | Phase 1 |
| Syscall interface | Planned | Minimal set: write, exit, getpid, read |
| Strict syscall validation | Planned | Argument validation, pointer copying |
| SMEP / SMAP | Planned | If CPU supports |
| Safe exception handling | Planned | All exceptions have defined handlers |

## Phase 4 — Multitasking and Process Security

| Feature | Status | Notes |
|---------|--------|-------|
| Scheduler | Planned | Round-robin or CFS-like |
| Process creation | Planned | fork/exec or equivalent |
| Separate address spaces | Planned | Per-process page tables |
| Process isolation | Planned | No cross-process memory access |
| Capability-based permissions | Planned | Unforgeable resource tokens |
| Least-privilege execution | Planned | Minimum privileges for games |
| Resource limits | Planned | CPU, memory, fd limits per process |
| Safe IPC | Planned | Validated message passing |

## Phase 5 — Storage and Filesystem

| Feature | Status | Notes |
|---------|--------|-------|
| initrd (ramdisk) | Planned | Early filesystem |
| FAT32 / ext2 | Planned | Disk filesystem drivers |
| Restricted filesystem access | Planned | Game sandbox paths |
| Verified boot chain | Planned | Signature verification of components |

## Phase 6 — Graphics, Input, Driver Security

| Feature | Status | Notes |
|---------|--------|-------|
| DRM/KMS GPU drivers | Planned | NVIDIA, AMD, Intel |
| IOMMU DMA protection | Planned | Isolate device DMA |
| Driver request validation | Planned | IOCTL/MMIO validation |
| User-space drivers | Planned | Explore where practical |
| Isolated hardware components | Planned | Drivers not trusted implicitly |

## Phase 7 — Gaming Focus and Game Sandbox

| Feature | Status | Notes |
|---------|--------|-------|
| Game-specific permission profiles | Planned | Per-game declared permissions |
| Game sandbox | Planned | Restricted install/save/device access |
| User consent for permissions | Planned | Prompt before granting |
| Application sandboxing | Planned | Games run restricted by default |
| GPU performance without kernel compromise | Planned | No unrestricted kernel access for games |

## Phase 8 — Boot, Update, and Privacy

| Feature | Status | Notes |
|---------|--------|-------|
| UEFI Secure Boot | Planned | Signed bootloader/kernel |
| Signed kernel and components | Planned | Cryptographic signatures |
| Signed update manifests | Planned | Verified updates |
| Atomic updates | Planned | Rollback on failure |
| Recovery and rollback protection | Planned | Anti-downgrade |
| No telemetry by default | Implemented | Core principle (Phase 1) |
| Transparent opt-in diagnostics | Planned | Later phases |

## Review Gates

Before advancing to the next phase, the following must be complete:
1. All phase features are **Implemented** and **Tested** under QEMU.
2. Security-sensitive code has undergone independent review.
3. Threat model is updated for new attack surfaces introduced.
4. No regressions in previous phase test scripts.
