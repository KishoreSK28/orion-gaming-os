# ORION kernel Makefile
# High-half x86_64 kernel, built with x86_64-elf cross-compiler

PREFIX ?= $(HOME)/orion-tools/x86_64-elf
TARGET = x86_64-elf
CC = $(PREFIX)/bin/$(TARGET)-gcc
LD = $(PREFIX)/bin/$(TARGET)-ld
OBJCOPY = $(PREFIX)/bin/$(TARGET)-objcopy
NASM = nasm

# Freestanding kernel compiler flags
CFLAGS = -std=gnu11 \
         -ffreestanding \
         -fno-stack-protector \
         -mno-red-zone \
         -Wall -Wextra -O2 \
         -nostdinc -nostdlib \
         -I include

ASFLAGS = -f elf64 -g

LDFLAGS = -T config/linker.ld -nostdlib -static -z max-page-size=0x1000

# Outputs
KERNEL_ELF = iso/boot/kernel.elf
KERNEL_BIN = kernel.bin
ISO = iso/orion.iso

# Sources
C_SRCS = $(shell find kernel -name '*.c' -type f)
ASM_SRCS = $(shell find kernel -name '*.asm' -type f)
OBJS = $(C_SRCS:.c=.o) $(ASM_SRCS:.asm=.o)

# ---------------------------------------------------------------
.PHONY: all clean run debug iso kernel

all: iso

# Compile C sources
%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# Assemble sources
%.o: %.asm
	@mkdir -p $(dir $@)
	$(NASM) $(ASFLAGS) $< -o $@

# Link kernel ELF (high-half)
kernel: $(KERNEL_ELF)

$(KERNEL_ELF): $(OBJS) config/linker.ld
	@mkdir -p $(dir $@)
	$(LD) $(LDFLAGS) -o $@ $(OBJS)
	@echo "Kernel linked: $@"

# Build bootable ISO with Limine
iso: $(KERNEL_ELF)
	@if [ ! -d boot/limine ]; then \
		echo "ERROR: boot/limine directory missing. Download Limine bootloader first."; \
		exit 1; \
	fi
	@mkdir -p iso/EFI/BOOT iso/boot/limine
	# Copy Limine EFI binary
	cp boot/limine/BootLoader.efi iso/EFI/BOOT/BOOTX64.EFI 2>/dev/null || \
	cp boot/limine/limine-uefi-cd.bin iso/boot/limine/ 2>/dev/null || \
	(echo "WARNING: Limine EFI binary not found in boot/limine"; echo "  Place Limine binaries there before building ISO")
	# Copy config
	cp config/limine.cfg iso/EFI/BOOT/limine.cfg 2>/dev/null || true
	# Copy kernel
	cp $(KERNEL_ELF) iso/boot/kernel.elf
	# Create El Torito UEFI-bootable ISO
	xorriso -as mkisofs \
		-e boot/limine/limine-uefi-cd.bin \
		-no-emul-boot -boot-load-size 4 -boot-info-table \
		--efi-boot iso/EFI/BOOT/BOOTX64.EFI \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		-o $(ISO) iso/ \
		2>/dev/null || \
	(echo "WARNING: xorriso ISO creation needs Limine boot images"; \
	 echo "  Kernel ELF available at: $(KERNEL_ELF)")
	@echo "ISO: $(ISO)"

clean:
	rm -f $(OBJS) $(KERNEL_BIN) $(KERNEL_ELF)
	rm -rf iso/boot iso/EFI
	@echo "Cleaned build artifacts"

run: iso
	./run.sh

debug: iso
	./debug.sh
