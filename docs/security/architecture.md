# ORION Security Architecture

ORION uses a **balanced security** approach: strong operating-system security
while preserving gaming performance, hardware compatibility, and user freedom.

Security is implemented **by design**, not bolted on afterward.

## Status Classification

| Area | Status |
|------|--------|
| Ring 0 / Ring 3 separation | Planned |
| NX memory protection | Planned |
| W^X memory policy | Planned |
| CR0.WP enforcement | Planned |
| SMEP / SMAP | Planned |
| ASLR / KASLR | Planned |
| Guard pages | Planned |
| Safe exception handling | Planned |
| Strict syscall validation | Planned |
| Kernel memory corruption protection | Planned |

## Kernel Security

### Privilege Separation
- Ring 0: kernel executes with full hardware privilege.
- Ring 3: user processes (including games) execute with restricted privilege.
- Transitions between rings occur only through validated syscalls and interrupts.

### Memory Protections
- **NX (No-Execute):** Data pages are never executable. Code pages are never writable.
- **W^X (Write XOR Execute):** A memory page is either writable or executable, never both.
- **CR0.WP:** Write-protect bit enforced so supervisor mode cannot write to read-only pages.
- **SMEP (Supervisor Mode Execution Prevention):** Kernel cannot execute user-space memory.
- **SMAP (Supervisor Mode Access Prevention):** Kernel cannot access user-space memory without explicitly opting in.
- **ASLR / KASLR:** Address space layout randomization for kernel and user-space mappings.
- **Guard pages:** Unmapped pages placed around stacks and sensitive allocations to detect overflows.

### Exception Handling
- Safe exception handling: all CPU exceptions have defined handlers that preserve system state.
- No silent exception swallowing; fatal kernel exceptions halt the system cleanly.

### System Calls
- Strict validation of all syscall arguments (pointers, lengths, handles).
- All user-provided pointers are copied into kernel space before use (no direct dereference of user pointers).
- Syscall table is read-only after boot (protected by CR0.WP + W^X).

## Process Security

- Separate virtual address spaces per process (4-level x86_64 paging).
- Process isolation: one process cannot read or write another process's memory.
- Capability-based permission model: processes hold unforgeable tokens for resources they are allowed to use.
- Least-privilege execution: games and applications run with the minimum privileges needed.
- Resource limits: CPU time, memory, and file descriptors are bounded per process.
- Safe IPC: message-passing with validated payloads; no shared-memory attacks by default.

## Application Security

- Application sandboxing: games run in a restricted environment by default.
- Game-specific permission profiles: each game declares the permissions it needs.
- Restricted filesystem access: a game can read its install directory and write to its save directory; nothing else by default.
- Controlled network access: network requires explicit permission; no background phone-home.
- Controlled hardware access: GPU/audio/input go through validated kernel interfaces.
- User consent for sensitive permissions: the user is prompted before granting new permissions.

## Driver Security

- Isolate hardware-specific components; drivers are not trusted implicitly.
- Validate all driver requests (IOCTLs, MMIO, DMA addresses).
- Protect DMA through IOMMU where supported; no unrestricted DMA access.
- Avoid unrestricted kernel access from drivers.
- Explore user-space driver architecture where practical (reduces kernel attack surface).

## Boot and Update Security

- UEFI Secure Boot: only signed bootloaders and kernels are allowed to run.
- Verified boot chain: each stage verifies the signature of the next stage before executing.
- Signed kernel and system components: cryptographic signatures on all boot-critical files.
- Signed update manifests: updates are signed and verified before application.
- Integrity verification: hash-based verification of system files at boot.
- Atomic updates: updates are applied atomically; a failed update rolls back to the previous known-good state.
- Recovery and rollback protection: prevents downgrade attacks.

## Privacy

- No hidden user monitoring.
- No unnecessary telemetry.
- Transparent diagnostic collection: any diagnostics are opt-in and clearly described.
- No unauthorized collection of game-library information.
- Users control optional telemetry; it is disabled by default.

## Legal and Licensing

- Respect applicable copyright and software licensing requirements.
- Do not implement DRM circumvention.
- Do not advertise piracy or copyright infringement.
- Third-party game stores and launchers remain the responsibility of their respective vendors.

## What is NOT in Scope for Phase 1

Phase 1 is a minimal bootable kernel. The following security features are **planned**, not implemented:
- Paging, process isolation, syscalls, sandboxing
- Signed boot chain, Secure Boot support
- Driver model with IOMMU protection
- Game sandbox

These will be introduced in later phases with appropriate security review.
