/**
 * @file kernel/arch/arm/armv6m/src/context.S
 * @brief ARMv6-M (Thumb-1) context switch (PendSV_Handler) and initial launch (arch_start_first_task).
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
#if ENABLE_STACK_GUARD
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
 * @note Never executes `wfi` inside handler mode. Enables interrupts via `cpsie i`.
 */
arch_start_first_task:
    cmp r0, #0
    beq .Lboot_idle
    adds r0, #16
    ldmia r0!, {r4-r7}
    mov r8, r4
    mov r9, r5
    mov r10, r6
    mov r11, r7
    subs r0, #32
    ldmia r0!, {r4-r7}
    adds r0, #16
    msr psp, r0
    movs r1, #2             /* Use PSP in Thread mode */
    msr control, r1
    isb
    cpsie i
    ldr r0, [sp, #0]        /* r0 = arg */
    ldr r1, [sp, #20]       /* r1 = on_exit */
    mov lr, r1
    ldr r1, [sp, #24]       /* r1 = halfword-aligned entry address */
    movs r2, #1
    orrs r1, r1, r2         /* Restore Thumb bit for direct branch */
    add sp, sp, #32         /* Discard initial 32-byte HW exception frame */
    bx r1

.Lboot_idle:
    ldr r1, =_estack
    msr msp, r1
    movs r1, #0             /* Use MSP in Thread mode */
    msr control, r1
    isb
    cpsie i
    b arch_idle_loop

    .align 2
    .thumb_func
/**
 * @brief PendSV exception handler with Thread-mode MSP idle (`EXC_RETURN 0xFFFFFFF9`).
 * @note Uses Thumb-1 instructions only and `PRIMASK` (ARMv6-M has no `BASEPRI`).
 *       Resets `MSP = _estack` on both task->idle and idle->task transitions to prevent
 *       any 32-byte hardware exception frame leak. Never executes `wfi` inside PendSV.
 */
PendSV_Handler:
    ldr r1, =sched_ctx
    ldr r3, [r1, #0]            /* r3 = old sched_ctx.current (NULL if waking from MSP idle) */
    cmp r3, #0
    beq .Lfrom_idle

    /* Save outgoing task context (r4-r11) onto PSP using Thumb-1 instructions. */
    mrs r0, psp
    subs r0, #32
    stmia r0!, {r4-r7}
    mov r4, r8
    mov r5, r9
    mov r6, r10
    mov r7, r11
    stmia r0!, {r4-r7}
    subs r0, #32
    str r0, [r3]                /* sched_ctx.current->stack_ptr = r0 */

#if ENABLE_STACK_GUARD
    mrs r2, primask
    cpsid i
    mov r1, lr
    push {r1, r2, r3, r4}
    bl sched_prepare_next_task
    pop {r1, r2, r3, r4}
    mov lr, r1
    cmp r0, #1                  /* SCHED_IDLE_TOKEN */
    beq .Lenter_idle
    cmp r0, #0
    beq .Lstay_idle
    msr primask, r2             /* Restore PRIMASK before restoring task */
    b .Lrestore_task
#else
    mrs r2, primask
    cpsid i
    b .Lcheck_pending
#endif

.Lfrom_idle:
    mrs r2, primask
    cpsid i
#if ENABLE_STACK_GUARD
    movs r0, #0
    mov r1, lr
    push {r1, r2, r3, r4}
    bl sched_prepare_next_task
    pop {r1, r2, r3, r4}
    mov lr, r1
    cmp r0, #1                  /* SCHED_IDLE_TOKEN */
    beq .Lenter_idle
    cmp r0, #0
    beq .Lstay_idle
    ldr r1, =_estack            /* Reset MSP on idle->task transition */
    msr msp, r1
    msr primask, r2             /* Restore PRIMASK before restoring task */
    b .Lrestore_task
#endif

.Lcheck_pending:
#if !ENABLE_STACK_GUARD
    ldr r0, [r1, #4]            /* r0 = sched_ctx.pending */
    cmp r0, #0
    beq .Lno_pending
    cmp r0, #1                  /* SCHED_IDLE_TOKEN */
    beq .Lenter_idle
    str r0, [r1, #0]            /* sched_ctx.current = sched_ctx.pending */
    mov r12, r0                 /* Preserve incoming TCB in hardware-saved r12 */
    movs r0, #0
    str r0, [r1, #4]            /* sched_ctx.pending = NULL */
#if ENABLE_SYNC
#if MINIMAL_PROFILE_S_TCB8
    ldr r0, =__start_tcbs
    mov r1, r12
    subs r0, r1, r0
    lsrs r0, r0, #3
    adds r0, r0, #1
    ldr r1, =sched_cur_id
    strb r0, [r1]
#else
    mov r0, r12
    push {r2, r3}
    mov r1, lr
    push {r1}
    mov r1, r12
    push {r1}
    bl sched_set_cur_id_from_tcb
    pop {r1}
    mov r12, r1
    pop {r1}
    mov lr, r1
    pop {r2, r3}
#endif
#endif
    cmp r3, #0
    bne .Lload_next
    ldr r0, =_estack            /* Reset MSP on idle->task transition */
    msr msp, r0
.Lload_next:
    msr primask, r2             /* Restore PRIMASK before restoring task */
    mov r1, r12
    ldr r0, [r1]                /* r0 = incoming task->stack_ptr */
    b .Lrestore_task

.Lno_pending:
    cmp r3, #0
    beq .Lstay_idle
    msr primask, r2             /* Restore PRIMASK before restoring task */
    ldr r0, [r3]                /* Resume current task */
    b .Lrestore_task
#endif

.Lenter_idle:
    ldr r1, =sched_ctx
    movs r0, #0
    str r0, [r1, #0]            /* sched_ctx.current = NULL */
    str r0, [r1, #4]            /* sched_ctx.pending = NULL */
#if ENABLE_SYNC && !ENABLE_STACK_GUARD
    ldr r1, =sched_cur_id
    strb r0, [r1]               /* sched_cur_id = 0 */
#endif
    ldr r1, =_estack
    subs r1, #32                /* Reserve minimal 32-byte HW exception frame */
    str r0, [r1, #0]            /* r0 */
    str r0, [r1, #4]            /* r1 */
    str r0, [r1, #8]            /* r2 */
    str r0, [r1, #12]           /* r3 */
    str r0, [r1, #16]           /* r12 */
    str r0, [r1, #20]           /* lr */
    ldr r2, =arch_idle_loop
    lsrs r2, r2, #1
    lsls r2, r2, #1             /* Halfword-aligned PC for exception return */
    str r2, [r1, #24]           /* pc */
    movs r2, #1
    lsls r2, r2, #24            /* xPSR: Thumb bit (0x01000000) */
    str r2, [r1, #28]           /* xPSR */
    msr msp, r1
    msr primask, r0             /* PRIMASK = 0 so DualTimer wakes CPU */
    ldr r1, =0xFFFFFFF9         /* Return to Thread mode using MSP */
    mov lr, r1
    bx lr

.Lstay_idle:
    msr primask, r2
    bx lr

.Lrestore_task:
    adds r0, #16
    ldmia r0!, {r4-r7}
    mov r8, r4
    mov r9, r5
    mov r10, r6
    mov r11, r7
    subs r0, #32
    ldmia r0!, {r4-r7}
    adds r0, #16
    msr psp, r0
    ldr r1, =0xFFFFFFFD         /* Return to Thread mode using PSP */
    mov lr, r1
    bx lr
    .ltorg
