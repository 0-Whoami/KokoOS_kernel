/**
 * @file kernel/include/kernel/sync.h
 * @brief Native kernel mutexes (with optional priority inheritance) and condition variables.
 */

#ifndef KERNEL_SYNC_H
#define KERNEL_SYNC_H

#include <kernel/config.h>
#include <kernel/status.h>
#include <kernel/task.h>
#include <kernel/waitq.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if ENABLE_SYNC

/**
 * @brief Native kernel mutex with optional 1-hop priority inheritance (`ENABLE_PI`).
 *
 * All-bits-zero (`MUTEX_INITIALIZER` / `.bss`) is a valid unlocked state.
 */
typedef struct mutex {
    uint8_t owner;  /**< Owning task index (`TASK_NONE` when unlocked). */
    uint8_t locked; /**< Non-zero when locked, `0` when unlocked. */
    waitq_t wq;     /**< Circular FIFO queue of tasks blocked waiting on this mutex. */
#if ENABLE_PI
    struct mutex *next_held; /**< Intrusive list link on owner's `held_mutexes`. */
#endif
} mutex_t;

/**
 * @brief Native kernel condition variable wait queue (`1` byte).
 *
 * All-bits-zero (`COND_INITIALIZER` / `.bss`) is a valid initialized state.
 */
typedef struct cond {
    waitq_t wq; /**< Circular FIFO queue of tasks blocked waiting on condition signal. */
} cond_t;

#ifdef __cplusplus
/** @brief Static zero initializer for `mutex_t`. */
#define MUTEX_INITIALIZER {}
#else
/** @brief Static zero initializer for `mutex_t`. */
#define MUTEX_INITIALIZER { 0 }
#endif

/** @brief Defines and initializes a static `mutex_t` variable named @p name. */
#define MUTEX_DEFINE(name) mutex_t name = MUTEX_INITIALIZER

/**
 * @brief Initializes a mutex to the unlocked state.
 *
 * @param[out] m Mutex to initialize.
 * @retval EOK     Initialized.
 * @retval -EINVAL `m` is `NULL`.
 */
int mutex_init(mutex_t *m) KERNEL_NONNULL(1);

/**
 * @brief Destroys an unlocked mutex.
 *
 * @param[in,out] m Mutex to destroy.
 * @retval EOK     Mutex is unlocked and destroyed.
 * @retval -EINVAL `m` is `NULL`.
 * @retval -EBUSY  Mutex is currently locked.
 */
int mutex_destroy(mutex_t *m) KERNEL_NONNULL(1);

/**
 * @brief Acquires @p m, blocking until available (boosting owner priority if `ENABLE_PI == 1`).
 *
 * @param[in,out] m Mutex to lock.
 * @retval EOK     Mutex acquired.
 * @retval -EINVAL `m` is `NULL`.
 */
int mutex_lock(mutex_t *m) KERNEL_NONNULL(1);

/**
 * @brief Attempts to acquire @p m without blocking.
 *
 * @param[in,out] m Mutex to lock.
 * @retval EOK     Mutex acquired.
 * @retval -EINVAL `m` is `NULL`.
 * @retval -EBUSY  Mutex is already locked.
 */
int mutex_trylock(mutex_t *m) KERNEL_NONNULL(1);

/**
 * @brief Releases @p m, restoring inherited priority across remaining held mutexes if `ENABLE_PI == 1`.
 *
 * @param[in,out] m Mutex to unlock.
 * @retval EOK     Mutex released.
 * @retval -EINVAL `m` is `NULL`.
 * @retval -EPERM  Mutex is not locked by the calling task.
 */
int mutex_unlock(mutex_t *m) KERNEL_NONNULL(1);

#if ENABLE_CONDVAR
#ifdef __cplusplus
/** @brief Static zero initializer for `cond_t`. */
#define COND_INITIALIZER {}
#else
/** @brief Static zero initializer for `cond_t`. */
#define COND_INITIALIZER { 0 }
#endif

/** @brief Defines and initializes a static `cond_t` variable named @p name. */
#define COND_DEFINE(name) cond_t name = COND_INITIALIZER

/**
 * @brief Initializes a condition variable.
 *
 * @param[out] c Condition variable to initialize.
 * @retval EOK     Initialized.
 * @retval -EINVAL `c` is `NULL`.
 */
int cond_init(cond_t *c) KERNEL_NONNULL(1);

/**
 * @brief Destroys an idle condition variable.
 *
 * @param[in,out] c Condition variable to destroy.
 * @retval EOK     No waiters present.
 * @retval -EINVAL `c` is `NULL`.
 * @retval -EBUSY  One or more tasks are waiting on `c`.
 */
int cond_destroy(cond_t *c) KERNEL_NONNULL(1);

/**
 * @brief Atomically releases @p m and waits on @p c, then re-acquires @p m.
 *
 * @param[in,out] c Condition variable.
 * @param[in,out] m Mutex owned by the calling task.
 * @retval EOK     Woken and mutex re-acquired.
 * @retval -EINVAL `c` or `m` is `NULL`.
 * @retval -EPERM  Calling task does not own `m`.
 */
int cond_wait(cond_t *c, mutex_t *m) KERNEL_NONNULL(1, 2);

#if ENABLE_TIMERS
/**
 * @brief Atomically releases @p m and waits on @p c up to @p timeout_us microseconds.
 *
 * @param[in,out] c          Condition variable.
 * @param[in,out] m          Mutex owned by the calling task.
 * @param[in]     timeout_us Relative timeout in microseconds.
 * @retval EOK        Signaled before timeout and mutex re-acquired.
 * @retval -ETIMEDOUT Timeout expired (mutex is still re-acquired before return).
 * @retval -EINVAL    `c` or `m` is `NULL`.
 * @retval -EPERM     Calling task does not own `m`.
 * @retval -EOVERFLOW `timeout_us` overflows tick conversion.
 */
int cond_wait_timeout_us(cond_t *c, mutex_t *m, uint64_t timeout_us) KERNEL_NONNULL(1, 2);
#endif /* ENABLE_TIMERS */

/**
 * @brief Wakes at most one waiter blocked on @p c.
 *
 * @param[in,out] c Condition variable.
 * @retval EOK     Waiter woken (or queue empty).
 * @retval -EINVAL `c` is `NULL`.
 */
int cond_signal(cond_t *c) KERNEL_NONNULL(1);

/**
 * @brief Wakes all waiters currently blocked on @p c.
 *
 * @param[in,out] c Condition variable.
 * @retval EOK     All waiters woken.
 * @retval -EINVAL `c` is `NULL`.
 */
int cond_broadcast(cond_t *c) KERNEL_NONNULL(1);
#endif /* ENABLE_CONDVAR */

#endif /* ENABLE_SYNC */

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_SYNC_H */
