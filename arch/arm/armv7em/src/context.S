/**
 * @file kernel/arch/arm/armv7em/src/context.S
 * @brief ARMv7E-M context switch (PendSV_Handler) and initial task launch (arch_start_first_task).
 */

#include <kernel/config.h>

#define MINIMAL_PROFILE_S_TCB8 \
    (UNIQUE_PRIORITIES && !ENABLE_TIMERS && !ENABLE_PI && \
     !ENABLE_TASK_JOIN && !ENABLE_TASK_ERRNO && !ENABLE_STACK_GUARD && !HAS_MPU)

    .syntax unified
    .thumb

    .global arch_start_first_task
    .global PendSV_Handler
    .extern _estack
    .extern arch_idle_loop
#if HAS_MPU || ENABLE_STACK_GUARD
    .extern sched_prepare_next_task
#elif ENABLE_SYNC
    .extern sched_cur_id
#if MINIMAL_PROFILE_S_TCB8
    .extern __start_tcbs
#else
    .extern sched_set_cur_id_from_tcb
#endif
#endif
    .extern sched_ctx

    .text
    .align 2
    .thumb_func
/**
 * @brief Launches the first scheduled task on PSP, or enters Thread-mode MSP idle if NULL.
 * @param r0 Initial task stack pointer (`uint32_t *first_sp`), or `NULL` to idle on MSP.
 * @note Never executes `wfi` inside handler mode. Clears `BASEPRI` and enables interrupts.
 */
arch_start_first_task:
    cmp r0, #0
    beq .Lboot_idle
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

.Lboot_idle:
    ldr r1, =_estack
    msr msp, r1
    movs r1, #0             /* Use MSP in Thread mode */
    msr control, r1
    isb
    msr basepri, r1
    isb
    cpsie i
    b arch_idle_loop

    .align 2
    .thumb_func
/**
 * @brief PendSV exception handler with Thread-mode MSP idle (`EXC_RETURN 0xFFFFFFF9`).
 * @note Saves outgoing context onto PSP outside `BASEPRI`, masks `BASEPRI` strictly
 *       across the `sched_ctx` swap, and restores incoming context outside `BASEPRI`.
 *       Resets `MSP = _estack` on both task->idle and idle->task transitions to prevent
 *       any 32-byte hardware exception frame leak. Never executes `wfi` inside PendSV.
 *       Exception return (`bx lr`) performs context synchronization without trailing `isb`.
 */
PendSV_Handler:
    ldr r1, =sched_ctx
    ldr r3, [r1, #0]            /* r3 = old sched_ctx.current (NULL if waking from MSP idle) */
    cmp r3, #0
    beq .Lfrom_idle

    /* Save outgoing task context onto PSP before masking BASEPRI. */
    mrs r0, psp
#if HAS_FPU
    tst lr, #0x10
    it eq
    vstmdbeq r0!, {s16-s31}
    stmdb r0!, {r4-r11, lr}
#else
    stmdb r0!, {r4-r11}
#endif
    str r0, [r3]                /* sched_ctx.current->stack_ptr = r0 */

#if HAS_MPU || ENABLE_STACK_GUARD
    mrs r2, basepri
    movs r0, #KERNEL_IRQ_PRIO
    msr basepri, r0
    isb
    push {r2, r3, lr}
    bl sched_prepare_next_task
    pop {r2, r3, lr}
    cmp r0, #1                  /* SCHED_IDLE_TOKEN */
    beq .Lenter_idle
    cmp r0, #0
    beq .Lstay_idle
    msr basepri, r2             /* Restore BASEPRI before ldmia/msr psp */
    b .Lrestore_task
#else
    mrs r2, basepri
    movs r0, #KERNEL_IRQ_PRIO
    msr basepri, r0
    isb
    b .Lcheck_pending
#endif

.Lfrom_idle:
    mrs r2, basepri
    movs r0, #KERNEL_IRQ_PRIO
    msr basepri, r0
    isb
#if HAS_MPU || ENABLE_STACK_GUARD
    movs r0, #0
    push {r2, r3, lr}
    bl sched_prepare_next_task
    pop {r2, r3, lr}
    cmp r0, #1                  /* SCHED_IDLE_TOKEN */
    beq .Lenter_idle
    cmp r0, #0
    beq .Lstay_idle
    ldr r1, =_estack            /* Reset MSP on idle->task transition */
    msr msp, r1
    msr basepri, r2             /* Restore BASEPRI before ldmia/msr psp */
    b .Lrestore_task
#endif

.Lcheck_pending:
#if !(HAS_MPU || ENABLE_STACK_GUARD)
    ldr r12, [r1, #4]           /* r12 = sched_ctx.pending */
    cmp r12, #0
    beq .Lno_pending
    cmp r12, #1                 /* SCHED_IDLE_TOKEN */
    beq .Lenter_idle
    str r12, [r1, #0]           /* sched_ctx.current = sched_ctx.pending */
    movs r0, #0
    str r0, [r1, #4]            /* sched_ctx.pending = NULL */
#if ENABLE_SYNC
#if MINIMAL_PROFILE_S_TCB8
    ldr r0, =__start_tcbs
    sub r0, r12, r0
    lsr r0, r0, #3
    adds r0, r0, #1
    ldr r1, =sched_cur_id
    strb r0, [r1]
#else
    push {r2, r3, r12, lr}
    mov r0, r12
    bl sched_set_cur_id_from_tcb
    pop {r2, r3, r12, lr}
#endif
#endif
    cmp r3, #0
    bne .Lload_next
    ldr r0, =_estack            /* Reset MSP on idle->task transition */
    msr msp, r0
.Lload_next:
    msr basepri, r2             /* Restore BASEPRI before ldmia/msr psp */
    ldr r0, [r12]               /* r0 = incoming task->stack_ptr */
    b .Lrestore_task

.Lno_pending:
    cmp r3, #0
    beq .Lstay_idle
    msr basepri, r2             /* Restore BASEPRI before ldmia/msr psp */
    ldr r0, [r3]                /* Resume current task */
    b .Lrestore_task
#endif

.Lenter_idle:
    ldr r1, =sched_ctx
    movs r0, #0
    str r0, [r1, #0]            /* sched_ctx.current = NULL */
    str r0, [r1, #4]            /* sched_ctx.pending = NULL */
#if ENABLE_SYNC && !(HAS_MPU || ENABLE_STACK_GUARD)
    ldr r1, =sched_cur_id
    strb r0, [r1]               /* sched_cur_id = 0 */
#endif
    ldr r1, =_estack
    sub r1, r1, #32             /* Reserve minimal 32-byte HW exception frame */
    str r0, [r1, #0]            /* r0 */
    str r0, [r1, #4]            /* r1 */
    str r0, [r1, #8]            /* r2 */
    str r0, [r1, #12]           /* r3 */
    str r0, [r1, #16]           /* r12 */
    str r0, [r1, #20]           /* lr */
    ldr r2, =arch_idle_loop
    bic r2, r2, #1              /* Halfword-aligned PC for exception return */
    str r2, [r1, #24]           /* pc */
    mov.w r2, #0x01000000       /* xPSR: Thumb bit */
    str r2, [r1, #28]           /* xPSR */
    msr msp, r1
    msr basepri, r0             /* BASEPRI = 0 so DualTimer (0xFF) wakes CPU */
    ldr lr, =0xFFFFFFF9         /* Return to Thread mode using MSP */
    bx lr

.Lstay_idle:
    msr basepri, r2
    bx lr

.Lrestore_task:
#if HAS_FPU
    ldmia r0!, {r4-r11, lr}
    tst lr, #0x10
    it eq
    vldmiaeq r0!, {s16-s31}
#else
    ldmia r0!, {r4-r11}
    ldr lr, =0xFFFFFFFD         /* Return to Thread mode using PSP */
#endif
    msr psp, r0
    bx lr
    .ltorg
