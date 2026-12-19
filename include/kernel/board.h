/**
 * @file kernel/include/kernel/board.h
 * @brief Board hardware timer port contract called by target architecture HALs.
 */

#ifndef KERNEL_BOARD_H
#define KERNEL_BOARD_H

#include <kernel/config.h>
#include <kernel/time.h>

#if !TARGET_HOST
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
#endif /* !TARGET_HOST */

#endif /* KERNEL_BOARD_H */
