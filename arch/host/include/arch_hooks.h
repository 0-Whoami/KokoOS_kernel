/**
 * @file kernel/arch/host/include/arch_hooks.h
 * @brief Deterministic host fake-clock and idle-injection hooks for kernel unit tests.
 */

#ifndef ARCH_HOST_HOOKS_H
#define ARCH_HOST_HOOKS_H

#include <kernel/time.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Enables (`1`) or disables (`0`) deterministic fake clock mode in host HAL. */
void arch_host_fake_clock_enable(int enable);

/** @brief Sets the fake monotonic counter value in `COUNTER_HZ` ticks. */
void arch_host_fake_clock_set(tick_t ticks);

/** @brief Advances the fake monotonic counter by @p delta ticks. */
void arch_host_fake_clock_advance(tick_t delta);

/** @brief Queries whether a host deadline is currently armed and writes its target to @p out. */
int arch_host_deadline_armed(tick_t *out);

/** @brief Marks a simulated pending timer/IRQ wakeup before `arch_idle_wait()`. */
void arch_host_set_pending_irq(int pending);

/** @brief Registers a callback executed inside `arch_idle_wait()` in fake-clock mode. */
void arch_host_set_idle_step_cb(void (*cb)(void));

#ifdef __cplusplus
}
#endif

#endif /* ARCH_HOST_HOOKS_H */
