# ORION — Custom x86_64 Gaming Operating System

ORION is a from-scratch x86_64 operating system designed primarily for gaming,
booted via UEFI using the Limine bootloader. It is written in freestanding C
and x86_64 assembly, targeting QEMU with OVMF for development and testing.

## Project vision

- Custom x86_64 operating system
- Primarily designed for gaming (desktop and laptop hardware)
- Long-term GPU support for NVIDIA, AMD and Intel
- Native games first; Windows game compatibility is a long-term goal
- Modular monolithic kernel (statically linked initially)
- C and Assembly
- UEFI boot via Limine
- QEMU for development and testing

## Repository structure

```
orion/
├── README.md
├── AGENTS.md
├── LICENSE
├── .gitignore
├── Makefile
├── build.sh
├── run.sh
├── debug.sh
├── config/
│   ├── linker.ld       # Kernel linker script (high-half)
│   └── limine.cfg      # Limine boot configuration
├── boot/limine/        # Limine bootloader binaries + ESP layout
├── kernel/
│   ├── arch/x86_64/    # Architecture-specific code (boot, GDT, IDT, paging, ...)
│   ├── drivers/        # Serial, framebuffer, keyboard, mouse, GPU stub
│   ├── mm/             # Physical/virtual memory, heap
│   ├── proc/           # Scheduler, syscalls, processes (later phases)
│   ├── fs/             # initrd, VFS, FAT (later phases)
│   ├── lib/            # string, printf, ...
│   └── main.c          # Kernel entry (kmain)
├── include/            # Public headers (kernel ABI)
├── tools/              # Cross-compiler build scripts
├── iso/                # Build output (bootable ISO)
├── docs/
│   ├── architecture.md
│   └── boot_process.md
└── tests/              # Automated QEMU test scripts
```

## Build requirements (Kali Linux)

```bash
sudo apt update
sudo apt install -y build-essential git make nasm xorriso mtools dosfstools \
  qemu-system-x86 qemu-utils ovmf gdb bison flex libgmp-dev libmpfr-dev \
  libmpc-dev texinfo
```

## Cross-compiler

Build a pinned `x86_64-elf` cross toolchain:

```bash
./tools/build-cross.sh
```

The cross-compiler is installed to `~/orion-tools/x86_64-elf` and is **not**
committed to git. Only the reproducible build script is versioned.

## Build and run

```bash
# Build the kernel and ISO
make

# Boot in QEMU (UEFI/OVMF)
./run.sh

# Boot with GDB attached
./debug.sh
```

## Phase 1 goal

A minimal kernel that boots via Limine + UEFI under QEMU and prints
"ORION kernel loaded" to the serial console, with framebuffer output
initialized if available.

## License

Original ORION Gaming OS code, scripts, configurations, and documentation are
licensed under the **ORION Non-Commercial Personal Use License v1.0**
(personal, educational, and non-commercial use only — no selling or commercial
use without written permission). See [LICENSE](LICENSE) for full terms and
third-party open-source component notices (Linux kernel GPL-2.0, Limine, Mesa,
Wayfire, PipeWire, Wine/DXVK, etc.).
