; ORION kernel entry point — x86_64, Limine boot protocol v12.x
;
; Limine loads kernel.elf, scans the .limine_req section delimited by
; __limine_requests_start and __limine_requests_end symbols for request
; structures. It processes each request and fills in the response pointer.
;
; Then Limine jumps to the kernel entry point with:
;   CPU in 64-bit long mode, identity-mapped (Limine-provided)
;   A valid stack
;   No arguments in registers (entry point takes void per Limine v12.x)
;
; IMPORTANT: The response variables (fb_response, mmap_response, etc.)
; are placed INLINE with their request entries. Limine writes the response
; pointer directly to the response field of each request. The kernel reads
; these variables after boot. They must NOT be separate variables located
; elsewhere in .limine_req, because Limine overwrites the response field,
; not the address stored in it.
;
; This file is architecture-specific and lives under kernel/arch/x86_64/.

[bits 64]
section .limine_req align=16

; --- Limine protocol constants (match include/orion/limine.h) ---

LIMINE_COMMON_MAGIC_0 equ 0xc7b1dd30df4c8b88
LIMINE_COMMON_MAGIC_1 equ 0x0a82e883a194f07b

LIMINE_REQUEST_REVISION equ 0

; --- Requests start marker ---
__limine_requests_start:
    dq 0xf6b8f4b39de7d1ae, 0xfab91a6940fcb9cf
    dq 0x785c6ed015d3e316, 0x181e920a7852b9d9

; --- Requests (each: id[4], revision, response) ---
; The response field is defined inline as a labeled variable so that
; Limine writes the response pointer directly to it, and the kernel
; reads it from the same address.

; Framebuffer request
    dq LIMINE_COMMON_MAGIC_0, LIMINE_COMMON_MAGIC_1
    dq 0x9d5827dcd881dd75, 0xa3148604f6fab11b
    dq LIMINE_REQUEST_REVISION
fb_response:   dq 0

; Memory map request
    dq LIMINE_COMMON_MAGIC_0, LIMINE_COMMON_MAGIC_1
    dq 0x67cf3d9d378a806f, 0xe304acdfc50c3c62
    dq LIMINE_REQUEST_REVISION
mmap_response: dq 0

; RSDP (ACPI) request
    dq LIMINE_COMMON_MAGIC_0, LIMINE_COMMON_MAGIC_1
    dq 0xc5e77b6b397e7b43, 0x27637845accdcf3c
    dq LIMINE_REQUEST_REVISION
rsdp_response: dq 0

; Firmware type request
    dq LIMINE_COMMON_MAGIC_0, LIMINE_COMMON_MAGIC_1
    dq 0x8c2f75d90bef28a8, 0x7045a4688eac00c3
    dq LIMINE_REQUEST_REVISION
fw_response:   dq 0

; HHDM (Higher Half Direct Map) request
    dq LIMINE_COMMON_MAGIC_0, LIMINE_COMMON_MAGIC_1
    dq 0x48dcf1cb8ad2b852, 0x63984e959a98244b
    dq LIMINE_REQUEST_REVISION
hhdm_response: dq 0

; --- Requests end marker ---
__limine_requests_end:
    dq 0xadc0e0531bb10d03, 0x9572709f31764c62

section .text

global _start
global fb_response
global mmap_response
global rsdp_response
global fw_response
global hhdm_response
extern kmain
extern __stack_top

; _start — kernel entry point called by Limine
; CPU is in 64-bit long mode, identity-mapped, with a valid stack.
_start:
    ; Set up our own stack (__stack_top from linker script)
    mov rsp, __stack_top

    ; Clear direction flag (string ops increment)
    cld

    ; Call kmain() — takes no arguments per Limine v12.x entry point
    call kmain

; Halt loop — infinite
.stop:
    cli
    hlt
    jmp .stop