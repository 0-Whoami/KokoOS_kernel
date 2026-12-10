/**
 * @file kernel/include/arch.h
 * @brief Hardware abstraction interface implemented by each target architecture backend.
 */

#ifndef ARCH_H
#define ARCH_H

#include "config_defaults.h"
#include <stddef.h>
#include <stdint.h>

/**
 * @brief Initializes architecture timers, interrupt priorities, and CPU/HAL state.
 *
 * On ARMv7E-M, resets the tick counter, sets PendSV and SysTick to lowest priority,
 * and starts SysTick at `TICK_HZ`. On the host backend, resets IRQ nesting depth
 * and records monotonic boot time.
 *
 * @pre Must be called once during boot via sched_init() before creating or running tasks.
 */
void arch_init(void);

/**
 * @brief Prepares an initial runnable task stack/context and returns its stack pointer.
 *
 * On ARMv7E-M, aligns the stack top to 8 bytes and constructs the initial hardware
 * exception frame (`xPSR`, `PC`, `LR`, `R12`, `R3..R0`), optional `EXC_RETURN` slot
 * when `HAS_FPU` is enabled, and zeroed `R11..R4`. On host, initializes a `ucontext_t`
 * inside the stack buffer.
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
 * On ARMv7E-M, restores initial software registers from `first_sp`, switches Thread
 * mode to PSP, enables interrupts, and jumps to the task entry (never returns).
 * On host, swaps from `boot_context` into the first task context and returns only
 * when arch_stop_scheduler() restores `boot_context`.
 *
 * @param[in] first_sp Stack pointer returned by arch_stack_init() for the initial task.
 * @pre arch_init() has completed and `first_sp` points to a valid initialized context.
 */
void arch_start_first_task(uint32_t *first_sp);

#if TARGET_ARMV7EM
#include "../arch/arm/armv7em/arch_inline.h"
#else
/**
 * @brief Switches execution from `*from_sp` to `to_sp` (or pends PendSV on ARM).
 *
 * On host, performs a synchronous `swapcontext()` when `*from_sp != to_sp`.
 * On ARMv7E-M, sets `PENDSVSET` in `SCB_ICSR` to defer the switch to PendSV.
 *
 * @param[in,out] from_sp Address of the outgoing task's saved stack pointer slot.
 * @param[in]     to_sp   Saved stack pointer of the incoming task.
 */
void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp);

/**
 * @brief Triggers a synchronous or deferred reschedule on the target architecture.
 *
 * On ARMv7E-M, pends PendSV (`SCB_ICSR`). On host, acts as a no-op because
 * context switches occur synchronously via arch_switch_context().
 *
 * @note Safe to call from both task and ISR contexts.
 */
void arch_yield(void);

/**
 * @brief Disables preemptive interrupts/signals and returns the prior state key.
 *
 * On ARMv7E-M, reads `BASEPRI` and raises it to `KERNEL_IRQ_PRIO` (leaving higher-priority
 * zero-latency ISRs unmasked). On host, increments the critical-section nesting counter and
 * returns its previous value.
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

/**
 * @brief Returns the monotonically increasing OS tick count since arch_init().
 *
 * @return Elapsed ticks in `TICK_HZ` units (wraps modulo 2^32).
 * @note Safe to call from both task and ISR contexts.
 */
uint32_t arch_tick_now(void);
#endif

/**
 * @brief Returns control to the host boot context or halts the CPU when idle.
 *
 * On host, restores `boot_context` saved by arch_start_first_task() so sched_start()
 * returns cleanly once no user tasks or sleepers remain. On ARMv7E-M, enters an
 * infinite `wfi` loop.
 *
 * @pre Called from the idle task with interrupts unlocked (`arch_irq_lock()` not held).
 */
_Noreturn void arch_stop_scheduler(void);

/**
 * @brief Enters adaptive low-power sleep for up to the specified number of ticks.
 *
 * On host, sleeps via `clock_nanosleep` for `ticks` (clamped to `>= 1`).
 * On ARMv7E-M, executes `wfi` and wakes on the next hardware interrupt regardless of `ticks`.
 *
 * @param[in] ticks Suggested maximum number of OS ticks to sleep.
 * @pre Must be called from the idle task with interrupts unlocked (`arch_irq_lock()` not held).
 */
void arch_idle_sleep(uint32_t ticks);

/**
 * @brief Saves the outgoing stack pointer and returns the next task's stack pointer.
 *
 * The architecture layer provides a weak default returning `current_sp`. The kernel
 * scheduler overrides this symbol to store `current_sp` in the outgoing task's TCB,
 * promote `sched_pending_next_task`, run stack guard / MPU updates, and return the
 * incoming task's `stack_ptr`.
 *
 * @param[in] current_sp Outgoing task's stack pointer after saving software registers.
 * @return Saved stack pointer of the task `PendSV_Handler` should resume.
 * @note Invoked by `PendSV_Handler` on ARMv7E-M with `BASEPRI` set to `KERNEL_IRQ_PRIO`
 *       when `HAS_MPU || ENABLE_STACK_GUARD` is enabled.
 */
uint32_t *arch_prepare_next_task(uint32_t *current_sp);

#if ENABLE_STACK_GUARD
/**
 * @brief Writes the stack-overflow canary word at the guard location of a task stack.
 *
 * @param[in] stack_base  Lowest address of the allocated stack buffer.
 * @param[in] stack_bytes Total size of the stack buffer in bytes.
 * @pre Called after arch_stack_init() so target context setup does not overwrite the canary.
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
 * Aligns `stack_base` up to a 32-byte boundary and configures `MPU_RBAR` / `MPU_RASR`
 * for region 7 so any read or write inside the bottom 32 bytes triggers MemManage.
 *
 * @param[in] stack_base Lowest address of the incoming task's stack buffer.
 * @pre `MPU_CTRL` (`PRIVDEFENA | ENABLE`) has been enabled in arch_init().
 */
void arch_mpu_set_stack_guard(const void *stack_base);
#endif

/**
 * @brief Returns the zero-based index of the least-significant set bit in `mask`.
 *
 * @param[in] mask Non-zero 32-bit bitmask (e.g., scheduler `ready_mask`).
 * @return Bit index in `[0, 31]` of the lowest set bit (`__builtin_ctz(mask)`).
 * @pre `mask != 0` (`__builtin_ctz(0)` is undefined behavior).
 * @note Pure computation; safe in both task and ISR contexts.
 */
static inline uint32_t arch_count_trailing_zeros32(uint32_t mask)
{
    return (uint32_t)__builtin_ctz(mask);
}

#endif /* ARCH_H */