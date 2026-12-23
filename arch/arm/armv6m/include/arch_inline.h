/**
 * @file kernel/arch/arm/armv6m/include/arch_inline.h
 * @brief Inline fast-path HAL primitives for ARMv6-M (PendSV, PRIMASK, and board timers).
 */

#ifndef ARCH_ARMV6M_INLINE_H
#define ARCH_ARMV6M_INLINE_H

#include <kernel/config.h>
#include <stdint.h>

/** @brief Signals `<kernel/arch.h>` that ARMv6-M defines fast-path HAL calls inline. */
#define ARCH_HAS_INLINE_FASTPATH 1

/** @brief System Control Block Interrupt Control and State Register. */
#define SCB_ICSR (*(volatile uint32_t *)0xE000ED04u)
/** @brief Bit 28 in SCB_ICSR used to pend the PendSV exception. */
#define PENDSVSET_BIT (1u << 28)

/**
 * @brief Pends PendSV in `SCB_ICSR` to defer a context switch on ARMv6-M.
 */
static inline void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)
{
    (void)from_sp;
    (void)to_sp;
    SCB_ICSR = PENDSVSET_BIT;
}

/**
 * @brief Pends PendSV in `SCB_ICSR` to trigger a deferred reschedule.
 */
static inline void arch_yield(void)
{
    SCB_ICSR = PENDSVSET_BIT;
}

/**
 * @brief Reads `PRIMASK` and disables configurable interrupts via `cpsid i`.
 */
static inline uint32_t arch_irq_lock(void)
{
    uint32_t primask;
    __asm__ volatile(
        "mrs %0, primask\n"
        "cpsid i\n"
        : "=&r"(primask)
        :
        : "memory");
    return primask;
}

/**
 * @brief Restores `PRIMASK` from a prior arch_irq_lock() key.
 */
static inline void arch_irq_unlock(uint32_t key)
{
    __asm__ volatile(
        "msr primask, %0\n"
        :
        : "r"(key)
        : "memory");
}

#if ENABLE_TIMERS && !defined(__ASSEMBLER__)
#include <kernel/board.h>

/** @brief Signals `<kernel/arch.h>` that ARMv6-M inlines timer wrappers onto `board_*`. */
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
#endif /* ENABLE_TIMERS && !__ASSEMBLER__ */

#endif /* ARCH_ARMV6M_INLINE_H */
