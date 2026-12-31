/**
 * @file kernel/arch/arm/armv7r/src/context.S
 * @brief ARMv7-R (Cortex-R5F) context switch (SVC_Handler / IRQ_Handler) and task launch.
 */

#include <kernel/config.h>

    .syntax unified
    .arm

    .global arch_start_first_task
    .global arch_dispatch_yield
    .global SVC_Handler
    .global IRQ_Handler
    .extern _estack
    .extern arch_idle_loop
    .extern arch_yield_pending
    .extern arch_irq_nest
    .extern sched_prepare_next_task
    .extern board_irq_dispatch

    .text
    .align 2

/**
 * @brief Launches the first scheduled task in System mode, or enters idle if NULL.
 * @param r0 Initial task stack pointer (`uint32_t *first_sp`), or `NULL` to idle.
 */
arch_start_first_task:
    cpsid i, #0x1F          /* System mode, IRQs masked */
    cmp r0, #0
    beq .Lboot_idle
    mov sp, r0
#if HAS_FPU
    vldmia sp!, {d0-d15}
    ldmia sp!, {r1, r2}     /* r1 = fpscr, r2 = pad */
    vmsr fpscr, r1
#endif
    ldmia sp!, {r0-r12, lr}
    rfeia sp!               /* Pops PC and CPSR (unmasks IRQs) */

.Lboot_idle:
    ldr sp, =_estack
    cpsie i
    b arch_idle_loop

/**
 * @brief Triggers a synchronous yield exception (`svc #0`) from System mode.
 */
arch_dispatch_yield:
    svc #0
    bx lr

/**
 * @brief Synchronous context-switch handler entered via `svc #0`.
 * @note Uses `srsdb sp!, #0x1F` to save `{lr_svc, spsr_svc}` on the active System-mode
 *       stack, saves task registers matching `arch_stack_init()`, invokes
 *       `sched_prepare_next_task()`, and returns atomically via `rfeia sp!`.
 */
    .align 2
SVC_Handler:
    srsdb sp!, #0x1F        /* Push {lr_svc, spsr_svc} onto System stack */
    cpsid i, #0x1F          /* Switch to System mode with IRQs masked */
    stmdb sp!, {r0-r12, lr}
#if HAS_FPU
    vmrs r1, fpscr
    mov r2, #0
    stmdb sp!, {r1, r2}     /* Keep d0 8-byte aligned */
    vstmdb sp!, {d0-d15}
#endif
    mov r4, sp              /* Preserve saved task SP across AAPCS alignment */
    bic sp, sp, #7          /* Ensure 8-byte stack alignment for C call */
    mov r0, r4
    bl sched_prepare_next_task
    cmp r0, #1              /* SCHED_IDLE_TOKEN */
    beq .Lenter_idle
    cmp r0, #0
    beq .Lresume_saved
    mov sp, r0              /* Switch to incoming task SP */
    b .Lrestore_frame

.Lresume_saved:
    mov sp, r4
    b .Lrestore_frame

/**
 * @brief IRQ handler with nesting support and deferred yield check on outermost exit.
 */
    .align 2
IRQ_Handler:
    sub lr, lr, #4          /* Adjust IRQ return address per ARMv7-R architecture */
    srsdb sp!, #0x1F        /* Push {lr_irq, spsr_irq} onto System stack */
    cpsid i, #0x1F          /* Switch to System mode with IRQs masked */
    stmdb sp!, {r0-r12, lr}
#if HAS_FPU
    vmrs r1, fpscr
    mov r2, #0
    stmdb sp!, {r1, r2}
    vstmdb sp!, {d0-d15}
#endif
    mov r4, sp              /* Preserve saved task SP across C calls */
    bic sp, sp, #7          /* Ensure 8-byte stack alignment for C calls */

    ldr r1, =arch_irq_nest
    ldr r2, [r1]
    add r2, r2, #1
    str r2, [r1]

    bl board_irq_dispatch

    ldr r1, =arch_irq_nest
    ldr r2, [r1]
    subs r2, r2, #1
    str r2, [r1]
    bne .Lirq_no_switch

    ldr r1, =arch_yield_pending
    ldr r2, [r1]
    cmp r2, #0
    beq .Lirq_no_switch
    mov r2, #0
    str r2, [r1]

    mov r0, r4
    bl sched_prepare_next_task
    cmp r0, #1              /* SCHED_IDLE_TOKEN */
    beq .Lenter_idle
    cmp r0, #0
    beq .Lirq_no_switch
    mov sp, r0
    b .Lrestore_frame

.Lirq_no_switch:
    mov sp, r4

.Lrestore_frame:
#if HAS_FPU
    vldmia sp!, {d0-d15}
    ldmia sp!, {r1, r2}
    vmsr fpscr, r1
#endif
    ldmia sp!, {r0-r12, lr}
    rfeia sp!

.Lenter_idle:
    ldr sp, =_estack
    cpsie i
    b arch_idle_loop
    .ltorg
