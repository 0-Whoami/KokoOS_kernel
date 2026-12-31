/**
 * @file kernel/include/kernel/time.h
 * @brief Public monotonic clock, compile-time constant-ratio conversion, and task sleep APIs.
 */

#ifndef KERNEL_TIME_H
#define KERNEL_TIME_H

#include <kernel/config.h>
#include <kernel/status.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

KERNEL_STATIC_ASSERT((COUNTER_HZ % 1000000ULL) == 0ULL && COUNTER_HZ >= 1000000ULL,
               "COUNTER_HZ must be a positive multiple of 1,000,000 Hz");

/** @brief Exact integer ticks per microsecond resolved at compile time. */
#define TICKS_PER_US (COUNTER_HZ / 1000000ULL)

#if COUNTER_BITS == 32
/** @brief Unsigned monotonic hardware counter tick type (`32`-bit). */
typedef uint32_t tick_t;
/** @brief Signed tick difference type for wrap-safe modular comparison (`32`-bit). */
typedef int32_t stick_t;
/** @brief Maximum single relative sleep/timeout delay in ticks (`2^30`). */
#define TICK_MAX_DELAY ((tick_t)(1u << 30))
#else
/** @brief Unsigned monotonic hardware counter tick type (`64`-bit). */
typedef uint64_t tick_t;
/** @brief Signed tick difference type for wrap-safe modular comparison (`64`-bit). */
typedef int64_t stick_t;
/** @brief Maximum single relative sleep/timeout delay in ticks (`2^62`). */
#define TICK_MAX_DELAY ((tick_t)(1ULL << 62))
#endif

/**
 * @brief Returns the configured monotonic hardware/test counter frequency in Hz (`COUNTER_HZ`).
 *
 * @return Counter frequency in ticks per second.
 */
static inline uint64_t time_counter_hz(void)
{
    return (uint64_t)COUNTER_HZ;
}

/**
 * @brief Returns the current monotonic counter timestamp in `COUNTER_HZ` ticks.
 *
 * @return Monotonic tick count (`COUNTER_BITS`-wide).
 */
tick_t time_now(void);

/**
 * @brief Returns elapsed microseconds since @p start (valid for intervals <= `TICK_MAX_DELAY`).
 *
 * @param[in] start Timestamp previously returned by time_now().
 * @return Elapsed microseconds.
 */
static inline uint64_t time_elapsed_us(tick_t start)
{
    tick_t delta = (tick_t)(time_now() - start);
#if TICKS_PER_US == 1ULL
    return (uint64_t)delta;
#else
    return (uint64_t)delta / (uint64_t)TICKS_PER_US;
#endif
}

#if COUNTER_BITS == 64
/**
 * @brief Returns the current monotonic elapsed time in microseconds (`COUNTER_BITS == 64` only).
 *
 * @return Monotonic microseconds since sched_init().
 */
uint64_t time_now_us(void);
#endif

/**
 * @brief Converts microseconds @p us to counter ticks with checked `TICK_MAX_DELAY` bounds.
 *
 * Rounds sub-tick non-zero durations up to `1` tick so non-zero sleeps never vanish.
 *
 * @param[in]  us        Duration in microseconds.
 * @param[out] out_ticks Resulting duration in `COUNTER_HZ` ticks.
 * @retval EOK        Conversion succeeded.
 * @retval -EINVAL    `out_ticks` is `NULL`.
 * @retval -EOVERFLOW Result exceeds `TICK_MAX_DELAY`.
 */
int time_us_to_ticks(uint64_t us, tick_t *out_ticks);

/**
 * @brief Suspends the calling task until wrap-safe monotonic timestamp @p abs_tick.
 *
 * @param[in] abs_tick Absolute monotonic deadline in `COUNTER_HZ` ticks (within `TICK_MAX_DELAY`).
 */
void task_sleep_until(tick_t abs_tick);

/**
 * @brief Suspends the calling task for @p ticks counter ticks (`0` yields).
 *
 * @param[in] ticks Relative sleep duration in `COUNTER_HZ` ticks (`<= TICK_MAX_DELAY`).
 * @retval EOK        Slept until deadline (or yielded when `ticks == 0`).
 * @retval -EOVERFLOW @p ticks exceeds `TICK_MAX_DELAY`.
 */
int task_sleep_ticks(tick_t ticks);

/**
 * @brief Suspends the calling task for @p us microseconds (`0` yields).
 *
 * Long sleeps exceeding `TICK_MAX_DELAY` ticks are chunked automatically.
 *
 * @param[in] us Relative sleep duration in microseconds.
 * @retval EOK        Slept until deadline (or yielded when `us == 0`).
 * @retval -EOVERFLOW Microsecond-to-64-bit-tick conversion overflows `uint64_t`.
 */
int task_sleep_us(uint64_t us);

/** @brief Maximum representable microsecond duration within `TICK_MAX_DELAY`. */
#define TIME_MAX_DELAY_US ((uint64_t)TICK_MAX_DELAY / (uint64_t)TICKS_PER_US)

#if !defined(__cplusplus) && (defined(__GNUC__) || defined(__clang__))
/** @brief Checked `task_sleep_us` macro rejecting out-of-range compile-time constants. */
#define task_sleep_us(us) (__extension__({                                        \
    uint64_t _k_us = (uint64_t)(us);                                              \
    KERNEL_STATIC_ASSERT(                                                               \
        __builtin_choose_expr(__builtin_constant_p(us), (uint64_t)(us), 0ULL) <=  \
            TIME_MAX_DELAY_US,                                                    \
        "Constant task_sleep_us() argument exceeds TICK_MAX_DELAY");              \
    (task_sleep_us)(_k_us);                                                       \
}))
#endif

/**
 * @brief Suspends the calling task for @p ms milliseconds (`0` yields).
 *
 * @param[in] ms Relative sleep duration in milliseconds.
 * @retval EOK        Slept until deadline (or yielded when `ms == 0`).
 * @retval -EOVERFLOW Duration overflows `uint64_t` ticks.
 */
static inline int task_sleep_ms(uint32_t ms)
{
    return (task_sleep_us)((uint64_t)ms * 1000ULL);
}

#if !defined(__cplusplus) && (defined(__GNUC__) || defined(__clang__))
/** @brief Checked `task_sleep_ms` macro rejecting out-of-range compile-time constants. */
#define task_sleep_ms(ms) (__extension__({                                        \
    uint32_t _k_ms = (uint32_t)(ms);                                              \
    KERNEL_STATIC_ASSERT(                                                               \
        __builtin_choose_expr(__builtin_constant_p(ms),                         \
                              (uint64_t)(ms) * 1000ULL, 0ULL) <= TIME_MAX_DELAY_US,\
        "Constant task_sleep_ms() argument exceeds TICK_MAX_DELAY");              \
    (task_sleep_ms)(_k_ms);                                                       \
}))
#endif

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_TIME_H */
