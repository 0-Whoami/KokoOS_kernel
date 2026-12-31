/**
 * @file kernel/arch/host/src/context_win64.S
 * @brief Windows x64 callee-save context switch using the Microsoft x64 ABI.
 */

#if defined(_WIN64) && defined(__x86_64__)
    .text
    .globl host_win64_swap
    .def host_win64_swap; .scl 2; .type 32; .endef
    .seh_proc host_win64_swap
host_win64_swap:
    pushq %rbx
    .seh_pushreg %rbx
    pushq %rbp
    .seh_pushreg %rbp
    pushq %rdi
    .seh_pushreg %rdi
    pushq %rsi
    .seh_pushreg %rsi
    pushq %r12
    .seh_pushreg %r12
    pushq %r13
    .seh_pushreg %r13
    pushq %r14
    .seh_pushreg %r14
    pushq %r15
    .seh_pushreg %r15
    subq $176, %rsp
    .seh_stackalloc 176
    movdqu %xmm6, 0(%rsp)
    .seh_savexmm %xmm6, 0
    movdqu %xmm7, 16(%rsp)
    .seh_savexmm %xmm7, 16
    movdqu %xmm8, 32(%rsp)
    .seh_savexmm %xmm8, 32
    movdqu %xmm9, 48(%rsp)
    .seh_savexmm %xmm9, 48
    movdqu %xmm10, 64(%rsp)
    .seh_savexmm %xmm10, 64
    movdqu %xmm11, 80(%rsp)
    .seh_savexmm %xmm11, 80
    movdqu %xmm12, 96(%rsp)
    .seh_savexmm %xmm12, 96
    movdqu %xmm13, 112(%rsp)
    .seh_savexmm %xmm13, 112
    movdqu %xmm14, 128(%rsp)
    .seh_savexmm %xmm14, 128
    movdqu %xmm15, 144(%rsp)
    .seh_savexmm %xmm15, 144
    stmxcsr 160(%rsp)
    fnstcw 164(%rsp)
    .seh_endprologue
    movq %rsp, (%rcx)
    movq %rdx, %rsp
    movdqu 0(%rsp), %xmm6
    movdqu 16(%rsp), %xmm7
    movdqu 32(%rsp), %xmm8
    movdqu 48(%rsp), %xmm9
    movdqu 64(%rsp), %xmm10
    movdqu 80(%rsp), %xmm11
    movdqu 96(%rsp), %xmm12
    movdqu 112(%rsp), %xmm13
    movdqu 128(%rsp), %xmm14
    movdqu 144(%rsp), %xmm15
    ldmxcsr 160(%rsp)
    fldcw 164(%rsp)
    addq $176, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rsi
    popq %rdi
    popq %rbp
    popq %rbx
    ret
    .seh_endproc

    .globl host_win64_trampoline
    .def host_win64_trampoline; .scl 2; .type 32; .endef
host_win64_trampoline:
    movq %r12, %rcx
    jmp host_x86_64_entry
#endif
