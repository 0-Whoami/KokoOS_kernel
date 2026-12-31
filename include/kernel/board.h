/**
 * @file kernel/include/kernel/board.h
 * @brief Board timer and host-platform port contracts called by architecture HALs.
 */

#ifndef KERNEL_BOARD_H
#define KERNEL_BOARD_H

#include <kernel/config.h>
#include <kernel/time.h>

#ifdef __cplusplus
extern "C" {
#endif

#if TARGET_HOST
/**
 * @brief Initializes host clock services before scheduler timekeeping starts.
 *
 * Implemented by the selected host board adapter.
 */
void board_host_init(void);

/**
 * @brief Reads the host's monotonic clock in nanoseconds.
 *
 * Implemented by the selected host board adapter; clock failures are fatal.
 *
 * @return Monotonic nanoseconds.
 */
uint64_t board_host_monotonic_ns(void);

/**
 * @brief Suspends the host thread for at least @p ns nanoseconds.
 *
 * Implemented by the selected host board adapter; unrecoverable wait failures
 * are fatal. POSIX adapters retry interrupted waits.
 *
 * @param[in] ns Requested relative wait duration.
 */
void board_host_sleep_ns(uint64_t ns);
#else
/**
 * @brief Initializes the board hardware timer used for monotonic ticks and deadlines.
 *
 * Implemented by the board port (`boards/<target>/src/`).
 */
void board_timer_init(void);

/**
 * @brief Reads the elapsed hardware counter ticks in `COUNTER_HZ` units.
 *
 * Implemented by the board port (`boards/<target>/src/`).
 *
 * @return Monotonic hardware tick count.
 */
tick_t board_counter_read(void);

/**
 * @brief Arms a one-shot hardware timer interrupt for absolute tick @p abs_tick.
 *
 * Implemented by the board port (`boards/<target>/src/`).
 *
 * @param[in] abs_tick Target counter tick at which to trigger sched_timer_isr().
 */
void board_deadline_set(tick_t abs_tick);

/**
 * @brief Disarms any pending one-shot hardware deadline interrupt.
 *
 * Implemented by the board port (`boards/<target>/src/`).
 */
void board_deadline_disable(void);

/**
 * @brief Returns non-zero if a board timer wakeup interrupt is currently pending.
 *
 * Implemented by the board port (`boards/<target>/src/`).
 *
 * @return Non-zero if pending, `0` otherwise.
 */
int board_deadline_pending(void);
#endif /* TARGET_HOST */

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_BOARD_H */
