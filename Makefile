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
         -fno-pie -fno-pic \
         -mno-red-zone \
         -mno-80387 -mno-mmx -mno-sse -mno-sse2 \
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
USER_INIT_ELF = build/user_init.elf
USER_FAULT_ELF = build/user_fault_test.elf
USER_BINS_HDR = include/orion/user_bins.h

USER_CFLAGS = -std=gnu11 -ffreestanding -fno-stack-protector -fno-pie -fno-pic \
              -mno-red-zone -mno-80387 -mno-mmx -mno-sse -mno-sse2 -Wall -Wextra -O2 -nostdlib
USER_LDFLAGS = -T user/user.ld -nostdlib -static -z max-page-size=0x1000

# Sources
C_SRCS = $(shell find kernel -name '*.c' -type f)
ASM_SRCS = $(shell find kernel -name '*.asm' -type f)
OBJS = $(C_SRCS:.c=.o) $(ASM_SRCS:.asm=.o)

# ---------------------------------------------------------------
.PHONY: all clean run debug iso kernel user_bins

all: iso

# Build freestanding Ring 3 ELF64 binaries and embed as C arrays
$(USER_INIT_ELF): user/init.c user/user.ld
	@mkdir -p build
	$(CC) $(USER_CFLAGS) -c user/init.c -o build/user_init.o
	$(LD) $(USER_LDFLAGS) -o $@ build/user_init.o

$(USER_FAULT_ELF): user/fault_test.c user/user.ld
	@mkdir -p build
	$(CC) $(USER_CFLAGS) -c user/fault_test.c -o build/user_fault_test.o
	$(LD) $(USER_LDFLAGS) -o $@ build/user_fault_test.o

$(USER_BINS_HDR): $(USER_INIT_ELF) $(USER_FAULT_ELF) tools/embed_elf.py
	python3 tools/embed_elf.py $(USER_BINS_HDR) $(USER_INIT_ELF) $(USER_FAULT_ELF)

kernel/main.o: $(USER_BINS_HDR)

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
	@rm -rf build/iso_root
	@mkdir -p build/iso_root/EFI/BOOT build/iso_root/EFI/limine build/iso_root/boot/limine iso
	cp boot/limine/BOOTX64.EFI build/iso_root/EFI/BOOT/BOOTX64.EFI
	cp config/limine.conf build/iso_root/EFI/BOOT/limine.conf
	cp config/limine.conf build/iso_root/EFI/limine/limine.conf
	cp config/limine.conf build/iso_root/boot/limine/limine.conf
	cp boot/limine/limine-uefi-cd.bin build/iso_root/boot/limine/limine-uefi-cd.bin
	@mdel -i build/iso_root/boot/limine/limine-uefi-cd.bin ::/EFI/BOOT/limine.conf 2>/dev/null || true
	cp $(KERNEL_ELF) build/iso_root/boot/kernel.elf
	xorriso -as mkisofs \
		-R -r -J \
		--efi-boot boot/limine/limine-uefi-cd.bin \
		-efi-boot-part --efi-boot-image --protective-msdos-label \
		-o $(ISO) build/iso_root
	@echo "ISO: $(ISO)"

clean:
	rm -f $(OBJS) $(KERNEL_BIN) $(KERNEL_ELF) $(USER_INIT_ELF) $(USER_FAULT_ELF) $(USER_BINS_HDR) build/user_init.o build/user_fault_test.o
	rm -rf iso/boot iso/EFI build/iso_root
	@echo "Cleaned build artifacts"

run: iso
	./run.sh

debug: iso
	./debug.sh
