; ORION x86_64 cooperative/preemptive kernel context switch
;
; void orion_context_switch(uint64_t **old_rsp, uint64_t *new_rsp);
;   rdi = &prev_task->rsp
;   rsi = next_task->rsp
;
; Saves System V AMD64 callee-saved registers (rbp, rbx, r12-r15) on the
; current stack, swaps RSP, restores the next task's callee-saved registers,
; and returns into the next task's saved RIP.

bits 64
default rel

section .text
global orion_context_switch

orion_context_switch:
    push rbp
    push rbx
    push r12
    push r13
    push r14
    push r15

    mov [rdi], rsp
    mov rsp, rsi

    pop r15
    pop r14
    pop r13
    pop r12
    pop rbx
    pop rbp
    ret

; void enter_usermode(uint64_t entry_rip, uint64_t user_rsp);
;   rdi = entry_rip
;   rsi = user_rsp
;
; Transitions CPU from Ring 0 to Ring 3 via iretq with:
;   SS     = 0x23 (GDT_SEL_USER_DATA | 3)
;   RSP    = user_rsp
;   RFLAGS = 0x202 (IF=1, reserved bit 1 set)
;   CS     = 0x1B (GDT_SEL_USER_CODE | 3)
;   RIP    = entry_rip
; Zeroes all general-purpose registers to prevent kernel register leaks.

global enter_usermode
enter_usermode:
    cli

    ; Load Ring 3 data segments
    mov ax, 0x23
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax

    ; Build iretq frame on kernel stack
    push qword 0x23         ; SS
    push rsi                ; RSP
    push qword 0x202        ; RFLAGS (IF=1)
    push qword 0x1B         ; CS
    push rdi                ; RIP

    ; Zero all general-purpose registers before dropping to Ring 3
    xor rax, rax
    xor rbx, rbx
    xor rcx, rcx
    xor rdx, rdx
    xor rsi, rsi
    xor rdi, rdi
    xor rbp, rbp
    xor r8,  r8
    xor r9,  r9
    xor r10, r10
    xor r11, r11
    xor r12, r12
    xor r13, r13
    xor r14, r14
    xor r15, r15

    iretq
