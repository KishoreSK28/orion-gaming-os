# ORION Gaming OS (Linux-Kernel Track)

This directory contains the Linux-kernel-based ORION Gaming OS build system,
kept cleanly separate from the Phase 1 from-scratch kernel in `../kernel/`.

## Quick Start

1. **Build the minimal ORION initramfs:**
   ```bash
   make -C linux-os initramfs
   ```

2. **Build your Linux kernel with ORION's gaming + sandbox + Waydroid config:**
   ```bash
   make -C linux-os kernel LINUX_SRC=/path/to/your/linux-source
   ```

3. **Boot in QEMU (or test with an already-compiled `bzImage` / `vmlinuz`):**
   ```bash
   make -C linux-os run
   # or with an existing kernel binary:
   make -C linux-os run KERNEL_IMAGE=/path/to/bzImage
   ```

4. **Run automated Phase 1 boot & capability verification:**
   ```bash
   make -C linux-os test KERNEL_IMAGE=/path/to/bzImage
   ```
