/**
 * @file kernel/include/kernel/internal/arch.h
 * @brief Architecture and board timer contract implemented by each target port.
 */

#ifndef ARCH_H
#define ARCH_H

#include <kernel/config.h>
#include <kernel/time.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @brief Initializes architecture timers, interrupt priorities, and CPU/HAL state.
 *
 * @pre Called once during boot via sched_init() before creating or running tasks.
 */
void arch_init(void);

/**
 * @brief Prepares an initial runnable task stack/context and returns its stack pointer.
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
 * @brief Starts execution of the first scheduled task.
 *
 * @param[in] first_sp Stack pointer returned by arch_stack_init() for the initial task.
 * @pre arch_init() has completed and `first_sp` points to a valid initialized context.
 */
void arch_start_first_task(uint32_t *first_sp);

#if TARGET_ARMV7EM
#include "../../../arch/arm/armv7em/include/arch_inline.h"
#else
/**
 * @brief Switches execution from `*from_sp` to `to_sp` (or pends PendSV on ARM).
 *
 * @param[in,out] from_sp Address of the outgoing task's saved stack pointer slot.
 * @param[in]     to_sp   Saved stack pointer of the incoming task.
 */
void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp);

/**
 * @brief Triggers a synchronous or deferred reschedule on the target architecture.
 *
 * @note Safe to call from both task and ISR contexts.
 */
void arch_yield(void);

/**
 * @brief Disables preemptive kernel interrupts/signals and returns the prior state key.
 *
 * @return Opaque state key to pass to the matching arch_irq_unlock() call.
 * @note Supports nested calls when keys are restored in LIFO order. Safe in task and ISR contexts.
 */
uint32_t arch_irq_lock(void);

/**
 * @brief Restores interrupt/signal state from a prior arch_irq_lock() key.
 *
 * @param[in] key Opaque state key returned by the matching arch_irq_lock() call.
 * @pre `key` must come from a preceding arch_irq_lock() call on the same execution path.
 * @note Safe in task and ISR contexts.
 */
void arch_irq_unlock(uint32_t key);
#endif

/**
 * @brief Returns the monotonic hardware/test counter frequency in Hz (`COUNTER_HZ`).
 *
 * @return Counter frequency in ticks per second.
 */
static inline uint64_t arch_counter_hz(void)
{
    return (uint64_t)COUNTER_HZ;
}

/**
 * @brief Reads the monotonic counter in ticks since arch_init().
 *
 * @return Monotonic counter value in `COUNTER_HZ` units (`COUNTER_BITS`-wide).
 * @note Safe to call from both task and ISR contexts.
 */
tick_t arch_counter_read(void);

/**
 * @brief Arms a one-shot timer interrupt for absolute counter timestamp @p abs_tick.
 *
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
 * @pre Caller holds arch_irq_lock().
 */
void arch_deadline_disable(void);

/**
 * @brief Returns non-zero if a timer/deadline interrupt is currently pending.
 *
 * Used inside the atomic idle sequence to prevent sleeping past an already-due event.
 *
 * @return Non-zero if a timer wakeup is pending, `0` otherwise.
 * @pre Caller holds arch_irq_lock().
 */
int arch_deadline_pending(void);

/**
 * @brief Atomically enables/unmasks interrupts and waits for the next wakeup event.
 *
 * Replaces `arch_irq_unlock(irq_key)` + WFI with an atomic sequence so no interrupt
 * between unlocking and entering sleep can be lost. Returns with interrupts locked
 * (`irq_key` re-acquired) or restores lock state as defined by the caller.
 *
 * On ARMv7E-M: enters `cpsid i`, drops `BASEPRI` to `0`, checks pending, executes
 * `dsb; wfi`, re-raises `BASEPRI` to `KERNEL_IRQ_PRIO`, executes `cpsie i; isb`.
 * On host: unlocks, sleeps until armed deadline (or bounded yield), and re-locks.
 *
 * @pre Caller holds arch_irq_lock() at nesting depth 1 (idle task).
 * @post Returns with arch_irq_lock() held at the same depth.
 */
void arch_idle_wait(void);

/**
 * @brief Returns control to the host boot context or halts the CPU.
 *
 * @pre Called from idle task (host exit) or fatal fault handler with interrupts unlocked.
 */
_Noreturn void arch_stop_scheduler(void);

/**
 * @brief Saves the outgoing stack pointer and returns the next task's stack pointer.
 *
 * @param[in] current_sp Outgoing task's stack pointer after saving software registers.
 * @return Saved stack pointer of the task `PendSV_Handler` should resume.
 */
uint32_t *arch_prepare_next_task(uint32_t *current_sp);

#if ENABLE_STACK_GUARD
/**
 * @brief Writes the stack-overflow canary word at the guard location of a task stack.
 *
 * @param[in] stack_base  Lowest address of the allocated stack buffer.
 * @param[in] stack_bytes Total size of the stack buffer in bytes.
 */
void arch_stack_guard_init(void *stack_base, size_t stack_bytes);

/**
 * @brief Verifies that a task's stack-overflow canary (and SP bounds on ARM) is intact.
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
 * @param[in] stack_base Lowest address of the incoming task's stack buffer.
 */
void arch_mpu_set_stack_guard(const void *stack_base);
#endif

#if !TARGET_HOST
/**
 * @brief Board-provided timer hardware initialization called by ARM arch_init().
 */
void board_timer_init(void);

/**
 * @brief Board-provided monotonic counter read called by ARM arch_counter_read().
 *
 * @return Elapsed hardware ticks in `COUNTER_HZ` units.
 */
tick_t board_counter_read(void);

/**
 * @brief Board-provided one-shot compare programmer called by ARM arch_deadline_set().
 *
 * @param[in] abs_tick Target counter tick at which to trigger sched_timer_isr().
 */
void board_deadline_set(tick_t abs_tick);

/**
 * @brief Board-provided one-shot compare disable called by ARM arch_deadline_disable().
 */
void board_deadline_disable(void);

/**
 * @brief Board-provided pending timer interrupt query called by ARM arch_deadline_pending().
 *
 * @return Non-zero if timer interrupt is pending, `0` otherwise.
 */
int board_deadline_pending(void);
#endif

/**
 * @brief Returns the zero-based index of the least-significant set bit in `mask`.
 *
 * @param[in] mask Non-zero 32-bit bitmask.
 * @return Bit index in `[0, 31]` of the lowest set bit.
 * @pre `mask != 0`.
 */
static inline uint32_t arch_count_trailing_zeros32(uint32_t mask)
{
    return (uint32_t)__builtin_ctz(mask);
}

#endif /* ARCH_H */
