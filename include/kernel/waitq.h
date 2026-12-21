/**
 * @file kernel/include/kernel/waitq.h
 * @brief Lightweight 2-byte FIFO task wait queue primitives.
 */

#ifndef KERNEL_WAITQ_H
#define KERNEL_WAITQ_H

#include <kernel/config.h>
#include <kernel/critical.h>
#include <kernel/task.h>
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Compact 2-byte FIFO wait queue storing task slot indices.
 */
typedef struct waitq {
    uint8_t head; /**< Head task slot ID, or `TASK_NONE` (0) when empty. */
    uint8_t tail; /**< Tail task slot ID, or `TASK_NONE` (0) when empty. */
} waitq_t;

#ifdef __cplusplus
static_assert(sizeof(waitq_t) == 2u, "waitq_t must be 2 bytes");
/** @brief Zero-initializer for a static or stack-allocated @ref waitq_t. */
#define WAITQ_INIT {}
#else
_Static_assert(sizeof(waitq_t) == 2u, "waitq_t must be 2 bytes");
/** @brief Zero-initializer for a static or stack-allocated @ref waitq_t. */
#define WAITQ_INIT { 0 }
#endif

/**
 * @brief Initializes a wait queue to empty.
 *
 * @param[out] wq Wait queue to initialize (non-null).
 */
KERNEL_NONNULL(1)
static inline void waitq_init(waitq_t *wq)
{
    wq->head = TASK_NONE;
    wq->tail = TASK_NONE;
}

/**
 * @brief Returns true when no tasks are waiting on the queue (atomic peek).
 *
 * @param[in] wq Wait queue to inspect (non-null).
 * @return `true` if empty, `false` otherwise.
 */
KERNEL_NONNULL(1)
static inline bool waitq_empty(const waitq_t *wq)
{
    return __atomic_load_n(&wq->head, __ATOMIC_ACQUIRE) == TASK_NONE;
}

/**
 * @brief Blocks the current task unconditionally on `wq` until woken.
 *
 * @pre Called from task context with scheduler running.
 * @param[in,out] wq Wait queue to wait on (non-null).
 */
void waitq_wait(waitq_t *wq) KERNEL_NONNULL(1);

/**
 * @brief Blocks the current task on `wq` inside an already-held critical section.
 *
 * @pre Interrupts are masked via critical_enter() returning `irq_key`; called after rechecking condition.
 * @post `irq_key` is released before returning to the caller upon wakeup.
 *
 * @param[in,out] wq      Wait queue to wait on (non-null).
 * @param[in]     irq_key Lock key returned by critical_enter().
 */
void waitq_wait_locked(waitq_t *wq, uint32_t irq_key) KERNEL_NONNULL(1);

/**
 * @brief Blocks the current task on `wq` until woken or `abs_deadline` expires.
 *
 * @pre Interrupts are masked via critical_enter() returning `irq_key`.
 * @post `irq_key` is released before returning to the caller.
 *
 * @param[in,out] wq           Wait queue to wait on (non-null).
 * @param[in]     abs_deadline Absolute counter deadline in ticks.
 * @param[in]     irq_key      Lock key returned by critical_enter().
 * @return `EOK` if woken by signal, or `-ETIMEDOUT` if deadline expired.
 */
int waitq_wait_until_locked(waitq_t *wq, tick_t abs_deadline, uint32_t irq_key) KERNEL_NONNULL(1);

/**
 * @brief Wakes at most one waiter from `wq` and reschedules if it has higher priority.
 *
 * Safe from task and ISR contexts.
 *
 * @param[in,out] wq Wait queue to wake from (non-null).
 * @return 1 if a task was woken, 0 if empty.
 */
int waitq_wake_one(waitq_t *wq) KERNEL_NONNULL(1);

/**
 * @brief Wakes all waiters on `wq` and reschedules if any has higher priority.
 *
 * Safe from task and ISR contexts.
 *
 * @param[in,out] wq Wait queue to drain (non-null).
 * @return Number of tasks woken.
 */
int waitq_wake_all(waitq_t *wq) KERNEL_NONNULL(1);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_WAITQ_H */
