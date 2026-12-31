/**
 * @file kernel/arch/riscv/rv32/include/arch_inline.h
 * @brief Inline fast-path HAL primitives for RISC-V (RV32 M-mode): mstatus lock, ecall yield, and timers.
 */

#ifndef ARCH_RISCV_RV32_INLINE_H
#define ARCH_RISCV_RV32_INLINE_H

#include <kernel/config.h>
#include <stdint.h>

/** @brief Signals `<kernel/arch.h>` that RV32 defines fast-path HAL calls inline. */
#define ARCH_HAS_INLINE_FASTPATH 1

/** @brief Machine-mode interrupt enable bit (`MIE`, bit 3) in `mstatus`. */
#define RISCV_MSTATUS_MIE (1u << 3)

#if !defined(__ASSEMBLER__)
/** @brief Non-zero when a context switch is deferred until leaving the outermost IRQ lock or trap. */
extern volatile uint32_t arch_yield_pending;
/** @brief Active interrupt trap nesting depth (`0` in task or idle context). */
extern volatile uint32_t arch_irq_nest;

/**
 * @brief Triggers a synchronous context switch trap via `ecall`.
 */
static inline void arch_dispatch_yield(void)
{
    __asm__ volatile("ecall" ::: "memory");
}

/**
 * @brief Requests a deferred context switch on RISC-V RV32.
 */
static inline void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)
{
    (void)from_sp;
    (void)to_sp;
    arch_yield_pending = 1u;
}

/**
 * @brief Requests a deferred reschedule on RISC-V RV32.
 *
 * Takes effect on the outermost arch_irq_unlock() in task context or on exit from
 * the outermost interrupt trap in ISR context.
 */
static inline void arch_yield(void)
{
    arch_yield_pending = 1u;
}

/**
 * @brief Reads `mstatus` and atomically clears `MIE` to disable machine interrupts.
 */
static inline uint32_t arch_irq_lock(void)
{
    uint32_t mstatus;
    __asm__ volatile(
        "csrrci %0, mstatus, 8\n"
        : "=r"(mstatus)
        :
        : "memory");
    return mstatus;
}

/**
 * @brief Restores `mstatus.MIE` from a prior arch_irq_lock() key.
 *
 * If interrupts become unmasked outside a trap while a yield is pending, clears
 * the pending flag and executes `ecall` to perform the switch synchronously.
 */
static inline void arch_irq_unlock(uint32_t key)
{
    if ((key & RISCV_MSTATUS_MIE) != 0u) {
        if (arch_yield_pending != 0u && arch_irq_nest == 0u) {
            arch_yield_pending = 0u;
            arch_dispatch_yield();
        }
        __asm__ volatile("csrsi mstatus, 8\n" ::: "memory");
    }
}

#if ENABLE_TIMERS
#include <kernel/board.h>

/** @brief Signals `<kernel/arch.h>` that RV32 inlines timer wrappers onto `board_*`. */
#define ARCH_HAS_INLINE_TIMERS 1

static inline tick_t arch_counter_read(void)
{
    return board_counter_read();
}

static inline void arch_deadline_set(tick_t abs_tick)
{
    board_deadline_set(abs_tick);
}

static inline void arch_deadline_disable(void)
{
    board_deadline_disable();
}

static inline int arch_deadline_pending(void)
{
    return board_deadline_pending();
}
#endif /* ENABLE_TIMERS */
#endif /* !__ASSEMBLER__ */

#endif /* ARCH_RISCV_RV32_INLINE_H */
