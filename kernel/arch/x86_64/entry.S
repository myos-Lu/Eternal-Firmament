.section .bss
.align 16
boot_stack_bottom:
    .skip 16384
boot_stack_top:

.section .startup, "ax"
.global _start
_start:
    cli
    lea boot_stack_top(%rip), %rsp
    mov %rcx, %rdi
    mov %rdx, %rsi
    andq $-16, %rsp
    call kernel_main
    cli
1:  hlt
    jmp 1b

.section .note.GNU-stack, "", @progbits
