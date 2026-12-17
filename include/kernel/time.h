/**
 * @file kernel/include/kernel/time.h
 * @brief Public monotonic clock, tick/microsecond conversion, and task sleep APIs.
 */

#ifndef KERNEL_TIME_H
#define KERNEL_TIME_H

#include <kernel/config.h>
#include <kernel/status.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Returns the current monotonic counter timestamp in `COUNTER_HZ` ticks.
 *
 * @return Monotonic tick count since sched_init().
 */
uint64_t time_now_ticks(void);

/**
 * @brief Returns the current monotonic elapsed time in microseconds.
 *
 * @return Monotonic microseconds since sched_init().
 */
uint64_t time_now_us(void);

/**
 * @brief Converts microseconds @p us to counter ticks with checked overflow.
 *
 * Rounds sub-tick non-zero durations up to `1` tick so non-zero sleeps never vanish.
 *
 * @param[in]  us        Duration in microseconds.
 * @param[out] out_ticks Resulting duration in `COUNTER_HZ` ticks.
 * @retval EOK        Conversion succeeded.
 * @retval -EINVAL    `out_ticks` is `NULL`.
 * @retval -EOVERFLOW Result exceeds `UINT64_MAX`.
 */
int time_us_to_ticks(uint64_t us, uint64_t *out_ticks);

/**
 * @brief Suspends the calling task until absolute counter timestamp @p abs_tick.
 *
 * @param[in] abs_tick Absolute monotonic deadline in `COUNTER_HZ` ticks.
 */
void task_sleep_until(uint64_t abs_tick);

/**
 * @brief Suspends the calling task for @p ticks counter ticks (`0` yields).
 *
 * @param[in] ticks Relative sleep duration in `COUNTER_HZ` ticks.
 * @retval EOK        Slept until deadline (or yielded when `ticks == 0`).
 * @retval -EOVERFLOW `now + ticks` overflows `UINT64_MAX`.
 */
int task_sleep_ticks(uint64_t ticks);

/**
 * @brief Suspends the calling task for @p us microseconds (`0` yields).
 *
 * @param[in] us Relative sleep duration in microseconds.
 * @retval EOK        Slept until deadline (or yielded when `us == 0`).
 * @retval -EOVERFLOW Duration overflows `uint64_t` ticks or deadline.
 */
int task_sleep_us(uint64_t us);

/**
 * @brief Suspends the calling task for @p ms milliseconds (`0` yields).
 *
 * @param[in] ms Relative sleep duration in milliseconds.
 * @retval EOK        Slept until deadline (or yielded when `ms == 0`).
 * @retval -EOVERFLOW Duration overflows ticks or deadline.
 */
static inline int task_sleep_ms(uint32_t ms)
{
    return task_sleep_us((uint64_t)ms * 1000ULL);
}

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_TIME_H */
