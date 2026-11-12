; ORION kernel entry point — x86_64, Limine boot protocol
;
; Limine loads kernel.elf, scans the .limine_req section for the
; limine_entry_point structure, processes the requests array, fills in
; response pointers, then jumps to _start with:
;   RDI = pointer to limine_entry_point
;   CPU in 64-bit long mode, identity-mapped (Limine-provided)
;
; This file is architecture-specific and lives under kernel/arch/x86_64/.

[bits 64]
section .limine_req align=16

; --- Limine protocol constants ---
LIMINE_ENTRY_POINT_MAGIC    equ 0xc7b1dd30df4c4b88
LIMINE_ENTRY_POINT_REVISION equ 0

LIMINE_FRAMEBUFFER_REQUEST  equ 1
LIMINE_FRAMEBUFFER_REVISION equ 0
LIMINE_MEMMAP_REQUEST       equ 3
LIMINE_MEMMAP_REVISION      equ 0
LIMINE_RSDP_REQUEST         equ 6
LIMINE_RSDP_REVISION        equ 0

; --- limine_entry_point structure ---
; Placed in .limine_req so Limine can find it.
limine_entry_point:
    dq LIMINE_ENTRY_POINT_MAGIC     ; magic
    dq LIMINE_ENTRY_POINT_REVISION  ; revision
    dq limine_requests              ; pointer to requests array
    dq limine_response              ; response pointer (filled by Limine)

; --- requests array (terminated by a zeroed entry) ---
limine_requests:
    ; Framebuffer request
    dq LIMINE_FRAMEBUFFER_REQUEST, LIMINE_FRAMEBUFFER_REVISION, fb_response
    ; Memory map request
    dq LIMINE_MEMMAP_REQUEST,       LIMINE_MEMMAP_REVISION,      mmap_response
    ; RSDP (ACPI) request
    dq LIMINE_RSDP_REQUEST,         LIMINE_RSDP_REVISION,        rsdp_response
    ; Terminator
    dq 0, 0, 0

; --- Response pointers (filled by Limine) ---
limine_response:
    dq 0
fb_response:
    dq 0
mmap_response:
    dq 0
rsdp_response:
    dq 0

section .text

global _start
extern kmain

; _start — kernel entry point called by Limine
; RDI = pointer to limine_entry_point
_start:
    ; Set up a temporary stack. Limine provides a stack, but we set our own
    ; to be safe. The stack is defined in the linker script (__stack_top).
    mov rsp, __stack_top

    ; Clear direction flag (string ops increment)
    cld

    ; Call kmain(limine_info) — RDI already holds the pointer
    call kmain

.halt:
    cli
    hlt
    jmp .halt