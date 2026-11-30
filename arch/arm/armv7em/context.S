#include "config_defaults.h"

    .syntax unified
    .thumb

    .global arch_start_first_task
    .global PendSV_Handler
    .extern arch_prepare_next_task

    .text
    .align 2
    .thumb_func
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
    cpsie i
    pop {r0-r3, r12, lr}
    ldr r12, [sp]           /* Entry point (PC) */
    add sp, sp, #8          /* Discard stacked PC and xPSR */
    bx r12

    .align 2
    .thumb_func
PendSV_Handler:
    cpsid i
    mrs r0, psp
#if HAS_FPU
    tst lr, #0x10
    it eq
    vstmdbeq r0!, {s16-s31}
    stmdb r0!, {r4-r11, lr}
#else
    stmdb r0!, {r4-r11}
#endif
    push {lr}
    bl arch_prepare_next_task
    pop {lr}
#if HAS_FPU
    ldmia r0!, {r4-r11, lr}
    tst lr, #0x10
    it eq
    vldmiaeq r0!, {s16-s31}
#else
    ldmia r0!, {r4-r11}
#endif
    msr psp, r0
    cpsie i
    bx lr
