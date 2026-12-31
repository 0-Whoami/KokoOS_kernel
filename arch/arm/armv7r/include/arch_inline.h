/**
 * @file kernel/arch/arm/armv7r/include/arch_inline.h
 * @brief Inline fast-path HAL primitives for ARMv7-R (Cortex-R5F): CPSR lock, deferred SVC yield, and timers.
 */

#ifndef ARCH_ARMV7R_INLINE_H
#define ARCH_ARMV7R_INLINE_H

#include <kernel/config.h>
#include <stdint.h>

/** @brief Signals `<kernel/arch.h>` that ARMv7-R defines fast-path HAL calls inline. */
#define ARCH_HAS_INLINE_FASTPATH 1

#if !defined(__ASSEMBLER__)
/** @brief Non-zero when a context switch is deferred until leaving the outermost IRQ lock or ISR. */
extern volatile uint32_t arch_yield_pending;
/** @brief Active IRQ handler nesting depth (`0` when running in System mode task/idle context). */
extern volatile uint32_t arch_irq_nest;

/**
 * @brief Dispatches a deferred task-context switch via `svc #0`.
 *
 * Implemented in `kernel/arch/arm/armv7r/src/context.S`.
 */
void arch_dispatch_yield(void);

/**
 * @brief Requests a deferred context switch on ARMv7-R.
 */
static inline void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)
{
    (void)from_sp;
    (void)to_sp;
    arch_yield_pending = 1u;
}

/**
 * @brief Requests a deferred reschedule on ARMv7-R.
 *
 * Takes effect on the outermost arch_irq_unlock() in task context or on exit from
 * the outermost `IRQ_Handler` in interrupt context.
 */
static inline void arch_yield(void)
{
    arch_yield_pending = 1u;
}

/**
 * @brief Reads `CPSR` and masks IRQ interrupts via `cpsid i`.
 */
static inline uint32_t arch_irq_lock(void)
{
    uint32_t cpsr;
    __asm__ volatile(
        "mrs %0, cpsr\n"
        "cpsid i\n"
        : "=&r"(cpsr)
        :
        : "memory");
    return cpsr;
}

/**
 * @brief Restores the IRQ mask bit from a prior arch_irq_lock() key.
 *
 * If IRQs become unmasked outside an ISR while a yield is pending, clears the
 * pending flag and triggers `svc #0` to perform the switch synchronously.
 */
static inline void arch_irq_unlock(uint32_t key)
{
    if ((key & 0x80u) == 0u) {
        if (arch_yield_pending != 0u && arch_irq_nest == 0u) {
            arch_yield_pending = 0u;
            arch_dispatch_yield();
        }
        __asm__ volatile("cpsie i\n" ::: "memory");
    }
}

#if ENABLE_TIMERS
#include <kernel/board.h>

/** @brief Signals `<kernel/arch.h>` that ARMv7-R inlines timer wrappers onto `board_*`. */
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

#endif /* ARCH_ARMV7R_INLINE_H */
