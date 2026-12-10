/**
 * @file kernel/arch/arm/armv7em/arch_inline.h
 * @brief Inline fast-path HAL primitives for ARMv7E-M (PendSV, BASEPRI, and tick read).
 */

#ifndef ARCH_ARMV7EM_INLINE_H
#define ARCH_ARMV7EM_INLINE_H

#include "config_defaults.h"
#include <stdint.h>

/** @brief System Control Block Interrupt Control and State Register. */
#define SCB_ICSR (*(volatile uint32_t *)0xE000ED04u)
/** @brief Bit 28 in SCB_ICSR used to pend the PendSV exception. */
#define PENDSVSET_BIT (1u << 28)

/** @brief Monotonic scheduler tick counter defined in kernel/src/sched.c. */
extern volatile uint32_t sched_tick_count;

/**
 * @brief Pends PendSV in `SCB_ICSR` to defer a context switch on ARMv7E-M.
 *
 * @param[in,out] from_sp Unused on ARMv7E-M (`PendSV_Handler` saves PSP directly).
 * @param[in]     to_sp   Unused on ARMv7E-M (`PendSV_Handler` reads `sched_pending_next_task`).
 */
static inline void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)
{
    (void)from_sp;
    (void)to_sp;
    SCB_ICSR = PENDSVSET_BIT;
}

/**
 * @brief Pends PendSV in `SCB_ICSR` to trigger a deferred reschedule.
 *
 * @note Safe to call from both task and ISR contexts.
 */
static inline void arch_yield(void)
{
    SCB_ICSR = PENDSVSET_BIT;
}

/**
 * @brief Reads `BASEPRI` and raises it to `KERNEL_IRQ_PRIO` to mask kernel-level IRQs.
 *
 * @return Previous `BASEPRI` value to pass to the matching arch_irq_unlock() call.
 * @note Supports nested calls when keys are restored in LIFO order. Safe in task and ISR contexts.
 */
static inline uint32_t arch_irq_lock(void)
{
    uint32_t basepri;
    __asm__ volatile(
        "mrs %0, basepri\n"
        "msr basepri, %1\n"
        "isb"
        : "=&r"(basepri)
        : "r"((uint32_t)KERNEL_IRQ_PRIO)
        : "memory");
    return basepri;
}

/**
 * @brief Restores `BASEPRI` from a prior arch_irq_lock() key.
 *
 * @param[in] key Previous `BASEPRI` value returned by the matching arch_irq_lock() call.
 * @pre `key` must come from a preceding arch_irq_lock() call on the same execution path.
 * @note Safe in task and ISR contexts.
 */
static inline void arch_irq_unlock(uint32_t key)
{
    __asm__ volatile(
        "msr basepri, %0\n"
        "isb"
        :
        : "r"(key)
        : "memory");
}

/**
 * @brief Returns the monotonically increasing OS tick count since arch_init().
 *
 * @return Elapsed ticks in `TICK_HZ` units (wraps modulo 2^32).
 * @note Reads `sched_tick_count` directly; safe to call from both task and ISR contexts.
 */
static inline uint32_t arch_tick_now(void)
{
    return sched_tick_count;
}

#endif /* ARCH_ARMV7EM_INLINE_H */
