/**
 * @file kernel/arch/riscv/rv32/src/context.S
 * @brief RISC-V (RV32 M-mode) trap entry/exit, context switch, and initial task launch.
 */

#include <kernel/config.h>

    .section .text
    .align 2

    .global arch_start_first_task
    .global trap_entry
    .extern _estack
    .extern arch_idle_loop
    .extern arch_stop_scheduler
    .extern arch_yield_pending
    .extern arch_irq_nest
    .extern sched_prepare_next_task
    .extern board_trap_irq

/**
 * @brief Launches the first scheduled task from its 128-byte context frame, or enters idle if NULL.
 * @param a0 Initial task stack pointer (`uint32_t *first_sp`), or `NULL` to idle.
 */
arch_start_first_task:
    beqz a0, .Lboot_idle
    mv sp, a0
    j .Lrestore_frame

.Lboot_idle:
    la sp, _estack
    csrsi mstatus, 8        /* Enable machine interrupts (MIE) */
    j arch_idle_loop

/**
 * @brief Direct-mode M-mode trap handler (`mtvec`).
 * @note Handles interrupts (MSB of `mcause` set) via `board_trap_irq(mcause)` and
 *       synchronous task yields (`mcause == 11`, M-mode `ecall`). Switches context
 *       via `sched_prepare_next_task()` when exiting an outermost trap with a yield pending.
 */
    .align 2
trap_entry:
    addi sp, sp, -128

    sw t0, 12(sp)           /* Save original t0/t1 before reading CSRs */
    sw t1, 16(sp)
    csrr t0, mepc
    csrr t1, mstatus
    sw t0, 0(sp)            /* mepc */
    sw t1, 4(sp)            /* mstatus */
    sw ra, 8(sp)
    sw t2, 20(sp)
    sw s0, 24(sp)
    sw s1, 28(sp)
    sw a0, 32(sp)
    sw a1, 36(sp)
    sw a2, 40(sp)
    sw a3, 44(sp)
    sw a4, 48(sp)
    sw a5, 52(sp)
    sw a6, 56(sp)
    sw a7, 60(sp)
    sw s2, 64(sp)
    sw s3, 68(sp)
    sw s4, 72(sp)
    sw s5, 76(sp)
    sw s6, 80(sp)
    sw s7, 84(sp)
    sw s8, 88(sp)
    sw s9, 92(sp)
    sw s10, 96(sp)
    sw s11, 100(sp)
    sw t3, 104(sp)
    sw t4, 108(sp)
    sw t5, 112(sp)
    sw t6, 116(sp)

    mv s0, sp               /* Save task frame pointer across C calls */
    csrr a0, mcause
    bltz a0, .Lhandle_irq   /* MSB set => interrupt */

    li t0, 11               /* M-mode ecall => synchronous yield */
    bne a0, t0, .Lfatal_trap

    lw t0, 0(s0)            /* Advance mepc past the 4-byte ecall instruction */
    addi t0, t0, 4
    sw t0, 0(s0)

    la t1, arch_yield_pending
    sw zero, 0(t1)
    j .Ldo_switch

.Lhandle_irq:
    la t1, arch_irq_nest
    lw t2, 0(t1)
    addi t2, t2, 1
    sw t2, 0(t1)

    call board_trap_irq

    la t1, arch_irq_nest
    lw t2, 0(t1)
    addi t2, t2, -1
    sw t2, 0(t1)
    bnez t2, .Lno_switch

    la t1, arch_yield_pending
    lw t2, 0(t1)
    beqz t2, .Lno_switch
    sw zero, 0(t1)

.Ldo_switch:
    mv a0, s0
    call sched_prepare_next_task
    li t0, 1                /* SCHED_IDLE_TOKEN */
    beq a0, t0, .Lenter_idle
    beqz a0, .Lno_switch
    mv sp, a0
    j .Lrestore_frame

.Lno_switch:
    mv sp, s0

.Lrestore_frame:
    lw t0, 0(sp)            /* mepc */
    lw t1, 4(sp)            /* mstatus */
    csrw mepc, t0
    csrw mstatus, t1
    lw ra, 8(sp)
    lw t0, 12(sp)
    lw t1, 16(sp)
    lw t2, 20(sp)
    lw s0, 24(sp)
    lw s1, 28(sp)
    lw a0, 32(sp)
    lw a1, 36(sp)
    lw a2, 40(sp)
    lw a3, 44(sp)
    lw a4, 48(sp)
    lw a5, 52(sp)
    lw a6, 56(sp)
    lw a7, 60(sp)
    lw s2, 64(sp)
    lw s3, 68(sp)
    lw s4, 72(sp)
    lw s5, 76(sp)
    lw s6, 80(sp)
    lw s7, 84(sp)
    lw s8, 88(sp)
    lw s9, 92(sp)
    lw s10, 96(sp)
    lw s11, 100(sp)
    lw t3, 104(sp)
    lw t4, 108(sp)
    lw t5, 112(sp)
    lw t6, 116(sp)
    addi sp, sp, 128
    mret

.Lenter_idle:
    la sp, _estack
    csrsi mstatus, 8        /* Enable MIE */
    j arch_idle_loop

.Lfatal_trap:
    j arch_stop_scheduler
