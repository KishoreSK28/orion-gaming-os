; ORION x86_64 GDT + TSS reload helper
;
; void gdt_flush(const void *gdtr, uint16_t cs, uint16_t ds, uint16_t tss);
;   rdi = pointer to 10-byte GDTR
;   rsi = kernel code selector (0x08)
;   rdx = kernel data selector (0x10)
;   rcx = TSS selector (0x28)

bits 64
default rel

section .text
global gdt_flush

gdt_flush:
    lgdt [rdi]

    mov ax, dx
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    ; Far return to reload CS
    push rsi
    lea rax, [rel .reload_cs]
    push rax
    retfq

.reload_cs:
    mov ax, cx
    ltr ax
    ret
