/**
 * @file kernel/include/kernel/waitq.h
 * @brief Lightweight 1-byte circular FIFO wait queue (`waitq_t`) and single-waiter slot (`wait1_t`).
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
 * @brief Compact 1-byte circular singly-linked FIFO wait queue storing the tail task ID.
 *
 * The queue head is `sched_tcb(tail)->next` when `tail != TASK_NONE`.
 */
typedef struct waitq {
    uint8_t tail; /**< Tail task slot ID, or `TASK_NONE` (0) when empty. */
} waitq_t;

/**
 * @brief Compact 1-byte single-waiter slot for SPSC IPC endpoints.
 */
typedef struct wait1 {
    uint8_t waiter; /**< Waiting task slot ID, or `TASK_NONE` (0) when empty. */
} wait1_t;

#ifdef __cplusplus
static_assert(sizeof(waitq_t) == 1u, "waitq_t must be 1 byte");
static_assert(sizeof(wait1_t) == 1u, "wait1_t must be 1 byte");
/** @brief Zero-initializer for a static or stack-allocated @ref waitq_t. */
#define WAITQ_INIT {}
/** @brief Zero-initializer for a static or stack-allocated @ref wait1_t. */
#define WAIT1_INIT {}
#else
KERNEL_STATIC_ASSERT(sizeof(waitq_t) == 1u, "waitq_t must be 1 byte");
KERNEL_STATIC_ASSERT(sizeof(wait1_t) == 1u, "wait1_t must be 1 byte");
/** @brief Zero-initializer for a static or stack-allocated @ref waitq_t. */
#define WAITQ_INIT { 0 }
/** @brief Zero-initializer for a static or stack-allocated @ref wait1_t. */
#define WAIT1_INIT { 0 }
#endif

/**
 * @brief Initializes a wait queue to empty.
 *
 * @param[out] wq Wait queue to initialize (non-null).
 */
KERNEL_NONNULL(1)
static inline void waitq_init(waitq_t *wq)
{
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
#if ARCH_SMP
    return __atomic_load_n(&wq->tail, __ATOMIC_ACQUIRE) == TASK_NONE;
#else
    uint8_t tail = __atomic_load_n(&wq->tail, __ATOMIC_RELAXED);
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    return tail == TASK_NONE;
#endif
}

/**
 * @brief Initializes a single-waiter slot to empty.
 *
 * @param[out] w Single-waiter slot to initialize (non-null).
 */
KERNEL_NONNULL(1)
static inline void wait1_init(wait1_t *w)
{
    w->waiter = TASK_NONE;
}

/**
 * @brief Returns true when no task is waiting on the single-waiter slot (atomic peek).
 *
 * @param[in] w Single-waiter slot to inspect (non-null).
 * @return `true` if empty, `false` otherwise.
 */
KERNEL_NONNULL(1)
static inline __attribute__((always_inline)) bool wait1_empty(const wait1_t *w)
{
#if ARCH_SMP
    return __atomic_load_n(&w->waiter, __ATOMIC_ACQUIRE) == TASK_NONE;
#else
    uint8_t waiter = __atomic_load_n(&w->waiter, __ATOMIC_RELAXED);
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    return waiter == TASK_NONE;
#endif
}

/**
 * @brief Blocks the current task on single-waiter slot @p w inside a held critical section.
 *
 * @pre Interrupts are masked via critical_enter() returning `irq_key`; slot @p w must be empty.
 * @post `irq_key` is released before returning to the caller upon wakeup.
 *
 * @param[in,out] w       Single-waiter slot to wait on (non-null).
 * @param[in]     irq_key Lock key returned by critical_enter().
 */
void wait1_wait_locked(wait1_t *w, uint32_t irq_key) KERNEL_NONNULL(1);

/**
 * @brief Wakes the waiting task on single-waiter slot @p w, if any.
 *
 * Safe from task and ISR contexts.
 *
 * @param[in,out] w Single-waiter slot to wake (non-null).
 * @return 1 if a task was woken, 0 if empty.
 */
int wait1_wake_one(wait1_t *w) KERNEL_NONNULL(1);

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

#if ENABLE_TIMERS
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
#endif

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
