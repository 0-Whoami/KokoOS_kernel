#ifndef ARCH_H
#define ARCH_H

#include <stddef.h>
#include <stdint.h>

/** Initializes architecture timers, interrupts, and CPU state. */
void arch_init(void);

/** Prepares an initial runnable task stack/context and returns its stack pointer. */
uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void (*entry)(void *), void *arg,
                          void (*on_exit)(void));

/** Starts execution of the first scheduled task (returns on host exit). */
void arch_start_first_task(uint32_t *first_sp);

/** Switches execution from *from_sp to to_sp (or triggers PendSV on ARM). */
void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp);

/** Returns control to the host boot context when no tasks remain (host only). */
_Noreturn void arch_stop_scheduler(void);

/** Triggers a synchronous/deferred reschedule on the target architecture. */
void arch_yield(void);

/** Disables preemptive interrupts/signals and returns the prior state key. */
uint32_t arch_irq_lock(void);

/** Restores interrupt/signal state from a prior arch_irq_lock() key. */
void arch_irq_unlock(uint32_t key);

/** Enters adaptive low-power sleep for up to the given number of ticks. */
void arch_idle_sleep(uint32_t ticks);

/** Returns monotonically increasing millisecond/tick count from target clock. */
uint32_t arch_tick_now(void);

/**
 * Scheduler overrides this weak default to save current_sp and return the
 * saved stack pointer of the task PendSV should resume.
 */
uint32_t *arch_prepare_next_task(uint32_t *current_sp);

/** Returns index of the least-significant set bit in a non-zero 32-bit mask. */
static inline uint32_t arch_count_trailing_zeros32(uint32_t mask)
{
    return (uint32_t)__builtin_ctz(mask);
}

#endif /* ARCH_H */