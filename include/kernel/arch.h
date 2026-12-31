/**
 * @file kernel/include/kernel/arch.h
 * @brief CPU architecture port contract implemented by `kernel/arch/<family>/<isa>/`.
 */

#ifndef KERNEL_ARCH_H
#define KERNEL_ARCH_H

#include <kernel/config.h>
#include <kernel/time.h>
#include <stddef.h>
#include <stdint.h>

#include <arch_inline.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Initializes architecture timers, interrupt priorities, and CPU/HAL state.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 *
 * @pre Called once during boot via sched_init() before creating or running tasks.
 */
void arch_init(void);

/**
 * @brief Prepares an initial runnable task stack/context and returns its stack pointer.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 *
 * @param[in] stack_base  Lowest address of the allocated stack buffer.
 * @param[in] stack_bytes Total size of the stack buffer in bytes (`>= 512` for user tasks).
 * @param[in] entry       Task entry function invoked with `arg`.
 * @param[in] arg         Opaque pointer passed as the argument to `entry`.
 * @param[in] on_exit     Exit handler invoked with `entry`'s return value when `entry` returns.
 * @return Initial saved stack pointer (or opaque context pointer) for the new task.
 */
uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *));

/**
 * @brief Starts execution of the first scheduled task (or enters idle when `first_sp == NULL`).
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 *
 * @param[in] first_sp Stack pointer returned by arch_stack_init(), or `NULL` for idle on ARM.
 * @pre arch_init() has completed.
 */
void arch_start_first_task(uint32_t *first_sp);

#if !defined(ARCH_HAS_INLINE_FASTPATH)
/**
 * @brief Switches execution from `*from_sp` to `to_sp` (or pends PendSV on ARM).
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/` or `<arch_inline.h>`).
 *
 * @param[in,out] from_sp Address of the outgoing task's saved stack pointer slot.
 * @param[in]     to_sp   Saved stack pointer of the incoming task.
 */
void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp);

/**
 * @brief Triggers a synchronous or deferred reschedule on the target architecture.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/` or `<arch_inline.h>`).
 *
 * @note Safe to call from both task and ISR contexts.
 */
void arch_yield(void);

/**
 * @brief Disables preemptive kernel interrupts/signals and returns the prior state key.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/` or `<arch_inline.h>`).
 *
 * @return Opaque state key to pass to the matching arch_irq_unlock() call.
 * @note Supports nested calls when keys are restored in LIFO order. Safe in task and ISR contexts.
 */
uint32_t arch_irq_lock(void);

/**
 * @brief Restores interrupt/signal state from a prior arch_irq_lock() key.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/` or `<arch_inline.h>`).
 *
 * @param[in] key Opaque state key returned by the matching arch_irq_lock() call.
 * @pre `key` must come from a preceding arch_irq_lock() call on the same execution path.
 * @note Safe in task and ISR contexts.
 */
void arch_irq_unlock(uint32_t key);
#endif /* !ARCH_HAS_INLINE_FASTPATH */

#if ENABLE_TIMERS && !defined(ARCH_HAS_INLINE_TIMERS)
/**
 * @brief Reads the monotonic counter in ticks since arch_init().
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 *
 * @return Monotonic counter value in `COUNTER_HZ` units (`COUNTER_BITS`-wide).
 * @note Safe to call from both task and ISR contexts.
 */
tick_t arch_counter_read(void);

/**
 * @brief Arms a one-shot timer interrupt for absolute counter timestamp @p abs_tick.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 * If @p abs_tick is already reached or too close to current time, the port
 * must arrange immediate wake/interrupt rather than wrapping around a full period.
 *
 * @param[in] abs_tick Absolute target timestamp in `COUNTER_HZ` ticks.
 * @pre Caller holds arch_irq_lock().
 */
void arch_deadline_set(tick_t abs_tick);

/**
 * @brief Disarms any pending one-shot deadline interrupt.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 *
 * @pre Caller holds arch_irq_lock().
 */
void arch_deadline_disable(void);

/**
 * @brief Returns non-zero if a timer/deadline interrupt is currently pending.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 * Used inside the atomic idle sequence to prevent sleeping past an already-due event.
 *
 * @return Non-zero if a timer wakeup is pending, `0` otherwise.
 * @pre Caller holds arch_irq_lock().
 */
int arch_deadline_pending(void);
#endif /* ENABLE_TIMERS && !ARCH_HAS_INLINE_TIMERS */

#if TARGET_HOST
/**
 * @brief Atomically enables/unmasks interrupts and waits for the next wakeup event.
 *
 * Implemented by the host port (`kernel/arch/host/src/`).
 *
 * @pre Caller holds arch_irq_lock() at nesting depth 1 (idle task).
 * @post Returns with arch_irq_lock() held at the same depth.
 */
void arch_idle_wait(void);
#else
/**
 * @brief Thread-mode MSP idle loop executed when no task is runnable on ARMv7E-M.
 */
KERNEL_NORETURN void arch_idle_loop(void);
#endif

/**
 * @brief Returns control to the host boot context or halts the CPU.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 *
 * @pre Called from idle task (host exit) or fatal fault handler with interrupts unlocked.
 */
KERNEL_NORETURN void arch_stop_scheduler(void);

#if ENABLE_STACK_GUARD
/**
 * @brief Writes the stack-overflow canary word at the guard location of a task stack.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 *
 * @param[in] stack_base  Lowest address of the allocated stack buffer.
 * @param[in] stack_bytes Total size of the stack buffer in bytes.
 */
void arch_stack_guard_init(void *stack_base, size_t stack_bytes);

/**
 * @brief Verifies that a task's stack-overflow canary (and SP bounds on ARM) is intact.
 *
 * Implemented by the port (`kernel/arch/<family>/<isa>/src/`).
 *
 * @param[in] stack_base Lowest address of the task's stack buffer.
 * @param[in] stack_ptr  Current or saved stack pointer of the task.
 * @return Non-zero if the stack guard is intact, `0` if overflow or corruption occurred.
 */
int arch_stack_guard_check(const void *stack_base, const uint32_t *stack_ptr);
#endif

#if HAS_MPU && TARGET_ARMV7EM
/**
 * @brief Programs ARMv7E-M MPU region 7 as a 32-byte No-Access guard at `stack_base`.
 *
 * Implemented by the port (`kernel/arch/arm/armv7em/src/`).
 *
 * @param[in] stack_base Lowest address of the incoming task's stack buffer.
 */
void arch_mpu_set_stack_guard(const void *stack_base);
#endif

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_ARCH_H */
