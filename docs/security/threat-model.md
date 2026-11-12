# ORION Security Threat Model

This document describes the threats ORION is designed to mitigate, the
assumptions it makes, and the risks it accepts.

## Assets to Protect

1. **Kernel integrity** — the kernel must not be modified or subverted by user code.
2. **Process memory** — one process must not read or write another process's memory.
3. **User data** — game saves, configuration, and personal files must not be accessed without permission.
4. **Hardware** — GPU, CPU, storage, and input devices must not be abused to damage hardware or exfiltrate data.
5. **User privacy** — game-library information and usage patterns must not be collected without consent.

## Threat Actors

| Actor | Motivation | Capability |
|-------|------------|------------|
| Malicious game | Exfiltrate data, mine crypto, attack other processes | Runs in Ring 3; can make syscalls; may attempt kernel exploits |
| Compromised game launcher | Steal game library, install unwanted software | User-level access; may try to read other users' game directories |
| Local attacker | Privilege escalation, persistence | Physical or local account access; can execute arbitrary code |
| Remote attacker (via game/network) | Code execution, data theft | Network-facing game code; may exploit network stack vulnerabilities |
| Supply-chain attacker | Compromise the OS itself | May tamper with kernel binaries, updates, or drivers before delivery |

## Threats and Mitigations

### T1: Kernel compromise via user process
- **Threat:** A game or application exploits a kernel vulnerability to execute code in Ring 0.
- **Mitigation:** Strict syscall validation, W^X, SMEP, SMAP, KASLR, guard pages, NX.
- **Residual risk:** Zero-day kernel exploits; mitigated by minimizing kernel attack surface and auditing.

### T2: Process-to-process memory access
- **Threat:** One game reads another game's memory (e.g., to steal credentials or cheat).
- **Mitigation:** Separate virtual address spaces; process isolation via paging.
- **Residual risk:** Side-channel attacks (Spectre/Meltdown-style); not fully mitigated in Phase 1.

### T3: Unauthorized filesystem access
- **Threat:** A game reads files outside its install/save directories (e.g., other users' game saves).
- **Mitigation:** Game sandbox; restricted filesystem access; capability-based permissions.
- **Residual risk:** None in Phase 1 (no multi-user or sandbox yet); planned for later phases.

### T4: Unauthorized hardware access
- **Threat:** A game uses DMA to read system memory or damage hardware.
- **Mitigation:** IOMMU protection for DMA; validated driver requests; no unrestricted kernel access from drivers.
- **Residual risk:** IOMMU not available on all hardware; driver model planned for later phases.

### T5: Bootkit / bootloader compromise
- **Threat:** Malware replaces the bootloader or kernel to persist across reboots.
- **Mitigation:** UEFI Secure Boot; verified boot chain; signed kernel and components.
- **Residual risk:** Secure Boot keys must be managed; planned for later phases.

### T6: Supply-chain compromise
- **Threat:** Attacker tampers with ORION binaries or updates before they reach the user.
- **Mitigation:** Signed update manifests; integrity verification; atomic updates with rollback.
- **Residual risk:** Key management and distribution infrastructure planned for later phases.

### T7: Privacy violation via telemetry
- **Threat:** OS silently collects game-library information or usage data.
- **Mitigation:** No hidden monitoring; no telemetry by default; transparent opt-in diagnostics.
- **Residual risk:** None by design; privacy is a core principle.

### T8: Denial of service via resource exhaustion
- **Threat:** A game consumes all CPU, memory, or disk resources, freezing the system.
- **Mitigation:** Resource limits per process; scheduler fairness (planned).
- **Residual risk:** Not fully mitigated in Phase 1 (no scheduler yet).

## Assumptions

1. The hardware is genuine and not malicious (no compromised CPU/firmware).
2. UEFI firmware behaves according to specification.
3. Limine bootloader is trusted to load the kernel correctly.
4. Users do not intentionally run untrusted kernel-level software.
5. Cryptographic primitives used for signing are secure (no custom cryptography).

## Risks Accepted (Documented)

| Risk | Reason | Phase |
|------|--------|-------|
| No full IDT / exception handling in Phase 1 | Minimal bootable kernel; exceptions halt the system | Phase 1 |
| No process isolation / paging in Phase 1 | Single kernel address space; no user processes yet | Phase 1 |
| No Secure Boot support in Phase 1 | QEMU development environment; Secure Boot keys not managed | Phase 1 |
| No sandbox / capability model in Phase 1 | No user processes yet | Phase 3+ |
| No IOMMU DMA protection in Phase 1 | No driver model yet | Phase 6+ |

## Security Boundaries

- **Kernel boundary:** Only kernel code executes in Ring 0. All user code runs in Ring 3.
- **Process boundary:** Each process has its own page table; cross-process memory access is impossible by design.
- **Sandbox boundary (planned):** Games are restricted to their install directory, save directory, and approved devices.
- **Hardware boundary (planned):** DMA and MMIO are mediated by drivers; IOMMU isolates devices.
