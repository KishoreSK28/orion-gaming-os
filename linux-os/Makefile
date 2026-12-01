# ORION Gaming OS (Linux-kernel track)

CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -Werror
LINUX_SRC ?= src/linux
KERNEL_IMAGE ?= build/bzImage

.PHONY: all tools initramfs rootfs desktop-rootfs uefi-image uefi-desktop-image sign kernel run run-rootfs run-uefi run-desktop-vm test test-rootfs test-tools test-hub test-uefi test-desktop test-phase8 test-phase9 hw-test hub session clean

all: tools initramfs rootfs

build:
	@mkdir -p build

tools: build build/orion-sandbox build/orion-run

build/orion-sandbox: tools/orion-sandbox.c | build
	$(CC) $(CFLAGS) -o $@ $<

build/orion-run: tools/orion-run.c | build
	$(CC) $(CFLAGS) -o $@ $<

initramfs: tools
	@./scripts/build-initramfs.sh

rootfs: tools
	@./scripts/build-rootfs.sh

uefi-image: rootfs
	@./scripts/build-uefi-image.sh

uefi-desktop-image: desktop-rootfs
	@ROOTFS_IMG=build/orion-desktop-rootfs.ext4 OUT_IMG=build/orion-desktop-uefi.img ./scripts/build-uefi-image.sh

sign: rootfs
	@./scripts/sign-secureboot.sh

run-uefi: uefi-image
	@qemu-system-x86_64 -machine q35 -enable-kvm -cpu host -m 4G -smp 4 -bios /usr/share/ovmf/OVMF.fd -drive file=build/orion-uefi.img,format=raw,if=virtio -device virtio-vga-gl -display sdl,gl=on -device qemu-xhci -device usb-tablet -serial stdio -no-reboot

run-desktop-vm: uefi-desktop-image
	@qemu-system-x86_64 -machine q35 -enable-kvm -cpu host -m 4G -smp 4 -bios /usr/share/ovmf/OVMF.fd -drive file=build/orion-desktop-uefi.img,format=raw,if=virtio -device virtio-vga-gl -display sdl,gl=on -device qemu-xhci -device usb-tablet -audiodev pa,id=snd0 -device ich9-intel-hda -device hda-duplex,audiodev=snd0 -serial stdio -no-reboot

test-uefi: rootfs
	@./tests/test_phase6_uefi_ab.sh

kernel:
	@LINUX_SRC="$(LINUX_SRC)" ./scripts/build-kernel.sh

run: initramfs
	@KERNEL_IMAGE="$(KERNEL_IMAGE)" ./scripts/run-qemu.sh

run-rootfs: rootfs
	@BOOT_MODE=rootfs KERNEL_IMAGE="$(KERNEL_IMAGE)" ./scripts/run-qemu.sh

test: initramfs
	@ORION_TEST=1 KERNEL_IMAGE="$(KERNEL_IMAGE)" ./scripts/run-qemu.sh

test-rootfs: rootfs
	@ORION_TEST=1 BOOT_MODE=rootfs KERNEL_IMAGE="$(KERNEL_IMAGE)" ./scripts/run-qemu.sh

test-tools: tools
	@./tests/test_sandbox_and_runner.sh

test-hub: tools
	@./tests/test_game_hub.sh

test-desktop: tools
	@./tests/test_phase7_desktop.sh

test-phase8: tools
	@./tests/test_phase8_hardware.sh

test-phase9: tools
	@./tests/test_phase9_connectivity.sh

hw-test: tools
	@./tools/orion-hw-test.sh

desktop-rootfs: tools
	@./scripts/build-desktop-rootfs.sh

hub: tools
	@python3 ./hub/orion-hub.py serve

session: tools
	@./desktop/orion-session.sh

clean:
	@rm -rf build
