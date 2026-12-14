/**
 * @file kernel/arch/arm/armv7em/context.S
 * @brief ARMv7E-M context switch (PendSV_Handler) and initial task launch (arch_start_first_task).
 */

#include "config_defaults.h"

    .syntax unified
    .thumb

    .global arch_start_first_task
    .global PendSV_Handler
#if HAS_MPU || ENABLE_STACK_GUARD
    .extern arch_prepare_next_task
#else
    .extern sched_current_task
    .extern sched_pending_next_task
#endif

    .text
    .align 2
    .thumb_func
/**
 * @brief Launches the first scheduled task and switches Thread mode to PSP.
 * @param r0 Initial task stack pointer (`uint32_t *first_sp`) returned by arch_stack_init().
 * @pre @p r0 points to software-saved `{r4-r11}` (or `{r4-r11, lr}` if `HAS_FPU`) followed by
 *      the 8-word hardware exception frame (`r0-r3, r12, lr, pc, xPSR`).
 * @note Sets `CONTROL` to `2` (Thread mode uses PSP), clears `BASEPRI`, enables interrupts
 *       via `cpsie i`, restores `r0-r3, r12, lr`, discards stacked PC/xPSR, and branches to entry.
 */
arch_start_first_task:
#if HAS_FPU
    ldmia r0!, {r4-r11, lr}
#else
    ldmia r0!, {r4-r11}
#endif
    msr psp, r0
    movs r1, #2             /* Use PSP in Thread mode */
    msr control, r1
    isb
    movs r1, #0
    msr basepri, r1
    isb
    cpsie i
    pop {r0-r3, r12, lr}
    ldr r12, [sp]           /* Halfword-aligned entry address from stacked PC */
    add sp, sp, #8          /* Discard stacked PC and xPSR */
    orr.w r12, r12, #1      /* Restore Thumb bit for the direct branch */
    bx r12

    .align 2
    .thumb_func
/**
 * @brief PendSV exception handler performing preemptive/cooperative task context switching.
 * @pre Triggered at lowest exception priority via `SCB_ICSR.PENDSVSET`; Thread mode uses PSP.
 * @note Masks interrupts up to `KERNEL_IRQ_PRIO` via `BASEPRI` while saving software (and optional
 *       FPU) registers onto PSP. Uses a fast inline TCB pointer swap when `!(HAS_MPU || ENABLE_STACK_GUARD)`,
 *       or calls `arch_prepare_next_task(psp)` when MPU/stack-guard checks are active. Restores
 *       incoming task registers, updates PSP, restores `BASEPRI`, and returns via `bx lr`.
 */
PendSV_Handler:
    mrs r2, basepri
    movs r1, #KERNEL_IRQ_PRIO
    msr basepri, r1
    isb
    mrs r0, psp
#if HAS_FPU
    tst lr, #0x10
    it eq
    vstmdbeq r0!, {s16-s31}
    stmdb r0!, {r4-r11, lr}
#else
    stmdb r0!, {r4-r11}
#endif
#if HAS_MPU || ENABLE_STACK_GUARD
    push {r2, lr}
    bl arch_prepare_next_task
    pop {r2, lr}
#else
    ldr r1, =sched_current_task
    ldr r3, [r1]                /* r3 = sched_current_task */
    cbz r3, 1f
    str r0, [r3]                /* sched_current_task->stack_ptr = r0 */
1:
    ldr r12, =sched_pending_next_task
    ldr r3, [r12]               /* r3 = sched_pending_next_task */
    cbz r3, 2f
    str r3, [r1]                /* sched_current_task = sched_pending_next_task */
    movs r1, #0
    str r1, [r12]               /* sched_pending_next_task = NULL */
    ldr r0, [r3]                /* r0 = sched_current_task->stack_ptr */
2:
#endif
#if HAS_FPU
    ldmia r0!, {r4-r11, lr}
    tst lr, #0x10
    it eq
    vldmiaeq r0!, {s16-s31}
#else
    ldmia r0!, {r4-r11}
#endif
    msr psp, r0
    msr basepri, r2
    isb
    bx lr
    .ltorg
