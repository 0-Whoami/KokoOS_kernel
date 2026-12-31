/**
 * @file kernel/arch/host/src/context_x86_64.S
 * @brief Fast SysV AMD64 callee-saved fiber context switch for x86_64 host targets.
 */

#if defined(__ELF__) && defined(__x86_64__) && !defined(__ILP32__)
    .text
    .globl host_x86_64_swap
    .type host_x86_64_swap, @function
/* void host_x86_64_swap(void **from_rsp, void *to_rsp) */
host_x86_64_swap:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
    .size host_x86_64_swap, .-host_x86_64_swap

    .globl host_x86_64_trampoline
    .type host_x86_64_trampoline, @function
host_x86_64_trampoline:
    movq %r12, %rdi
    jmp host_x86_64_entry
    .size host_x86_64_trampoline, .-host_x86_64_trampoline

    .section .note.GNU-stack,"",@progbits
#endif
