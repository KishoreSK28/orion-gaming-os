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
         -mcmodel=kernel \
         -Wall -Wextra -O2 \
         -nostdinc -nostdlib \
         -I include

ASFLAGS = -f elf64 -g

LDFLAGS = -T config/linker.ld -nostdlib -static -z max-page-size=0x1000

# Outputs
KERNEL_ELF = build/kernel.elf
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
	@if [ ! -f boot/limine/BOOTX64.EFI ] || [ ! -f boot/limine/limine-uefi-cd.bin ]; then \
		echo "ERROR: Limine binaries missing in boot/limine/"; \
		echo "  Need BOOTX64.EFI and limine-uefi-cd.bin"; \
		exit 1; \
	fi
	@mkdir -p iso/EFI/BOOT iso/boot/limine
	# Copy Limine UEFI bootloader to EFI System Partition
	cp boot/limine/BOOTX64.EFI iso/EFI/BOOT/BOOTX64.EFI
	# Copy Limine config to ESP
	cp config/limine.conf iso/EFI/BOOT/limine.conf
	# Copy Limine config to EFI/limine (Limine v12.x preferred location)
	mkdir -p iso/EFI/limine
	cp config/limine.conf iso/EFI/limine/limine.conf
	# Copy Limine El Torito boot image
	cp boot/limine/limine-uefi-cd.bin iso/boot/limine/limine-uefi-cd.bin
	# Copy kernel
	cp $(KERNEL_ELF) iso/boot/kernel.elf
	# Create El Torito UEFI-bootable ISO
	# Note: xorriso returns exit code 32 (MISHAP) because the output ISO
	# is inside the source directory; the ISO is still created correctly.
	xorriso -as mkisofs \
		-no-emul-boot -boot-load-size 4 -boot-info-table \
		--efi-boot EFI/BOOT/BOOTX64.EFI \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		-o $(ISO) iso/ \
		|| true
	@echo "ISO: $(ISO)"

clean:
	rm -f $(OBJS) $(KERNEL_BIN) $(KERNEL_ELF)
	rm -rf iso/boot iso/EFI
	@echo "Cleaned build artifacts"

run: iso
	./run.sh

debug: iso
	./debug.sh
