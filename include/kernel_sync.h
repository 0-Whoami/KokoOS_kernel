/**
 * @file kernel/include/sync.h
 * @brief Native kernel mutexes (with nested priority inheritance) and condition variables.
 */

#ifndef KERNEL_SYNC_H
#define KERNEL_SYNC_H

#include "kernel_config.h"
#include "kernel_status.h"
#include "sched.h"
#include <stdint.h>

#if ENABLE_SYNC

/** @brief Default non-recursive mutex type. */
#define MUTEX_NORMAL 0u

/**
 * @brief Native kernel mutex with optional nested priority inheritance.
 */
typedef struct mutex {
#if MUTEX_PRIORITY_INHERIT
    struct mutex *next_held; /**< Next mutex in owner's held_mutexes intrusive list. */
#endif
    uint8_t       owner;     /**< Slot ID of owning task, or `TASK_NONE` when unlocked. */
    uint8_t       wait_head; /**< Head slot ID of blocked waiters (`TASK_NONE` when empty). */
    uint8_t       wait_tail; /**< Tail slot ID of blocked waiters (`TASK_NONE` when empty). */
    uint8_t       locked;    /**< Lock state (`0` = unlocked, `1` = locked). */
    uint8_t       type;      /**< Mutex type attribute (`MUTEX_NORMAL`). */
} mutex_t;

#if MUTEX_PRIORITY_INHERIT
/** @brief Static zero-initializer for a `mutex_t`. */
#define MUTEX_INITIALIZER { NULL, TASK_NONE, TASK_NONE, TASK_NONE, 0u, MUTEX_NORMAL }
#else
/** @brief Static zero-initializer for a `mutex_t`. */
#define MUTEX_INITIALIZER { TASK_NONE, TASK_NONE, TASK_NONE, 0u, MUTEX_NORMAL }
#endif

/** @brief Defines and initializes a static `mutex_t` variable named @p name. */
#define MUTEX_DEFINE(name) mutex_t name = MUTEX_INITIALIZER

/**
 * @brief Initializes a mutex to the unlocked state.
 *
 * @param[out] m Mutex to initialize.
 * @retval K_OK     Initialized.
 * @retval K_EINVAL `m` is `NULL`.
 */
int mutex_init(mutex_t *m);

/**
 * @brief Destroys an unlocked mutex.
 *
 * @param[in,out] m Mutex to destroy.
 * @retval K_OK     Mutex is unlocked and destroyed.
 * @retval K_EINVAL `m` is `NULL`.
 * @retval K_EBUSY  Mutex is currently locked.
 */
int mutex_destroy(mutex_t *m);

/**
 * @brief Acquires @p m, blocking until available (boosting owner priority if configured).
 *
 * @param[in,out] m Mutex to lock.
 * @retval K_OK     Mutex acquired.
 * @retval K_EINVAL `m` is `NULL`.
 */
int mutex_lock(mutex_t *m);

/**
 * @brief Attempts to acquire @p m without blocking.
 *
 * @param[in,out] m Mutex to lock.
 * @retval K_OK     Mutex acquired.
 * @retval K_EINVAL `m` is `NULL`.
 * @retval K_EBUSY  Mutex is already locked.
 */
int mutex_trylock(mutex_t *m);

/**
 * @brief Releases @p m, restoring inherited priority across remaining held mutexes.
 *
 * @param[in,out] m Mutex to unlock.
 * @retval K_OK     Mutex released.
 * @retval K_EINVAL `m` is `NULL`.
 * @retval K_EPERM  Mutex is not locked by the calling task.
 */
int mutex_unlock(mutex_t *m);

#if ENABLE_CONDVAR
/**
 * @brief Native kernel condition variable wait queue.
 */
typedef struct cond {
    uint8_t wait_head; /**< Head slot ID of waiting tasks (`TASK_NONE` when empty). */
    uint8_t wait_tail; /**< Tail slot ID of waiting tasks (`TASK_NONE` when empty). */
} cond_t;

/** @brief Static zero-initializer for a `cond_t`. */
#define COND_INITIALIZER { TASK_NONE, TASK_NONE }

/** @brief Defines and initializes a static `cond_t` variable named @p name. */
#define COND_DEFINE(name) cond_t name = COND_INITIALIZER

/**
 * @brief Initializes a condition variable.
 *
 * @param[out] c Condition variable to initialize.
 * @retval K_OK     Initialized.
 * @retval K_EINVAL `c` is `NULL`.
 */
int cond_init(cond_t *c);

/**
 * @brief Destroys an idle condition variable.
 *
 * @param[in,out] c Condition variable to destroy.
 * @retval K_OK     No waiters present.
 * @retval K_EINVAL `c` is `NULL`.
 * @retval K_EBUSY  One or more tasks are waiting on `c`.
 */
int cond_destroy(cond_t *c);

/**
 * @brief Atomically releases @p m and waits on @p c, then re-acquires @p m.
 *
 * @param[in,out] c Condition variable.
 * @param[in,out] m Mutex owned by the calling task.
 * @retval K_OK     Woken and mutex re-acquired.
 * @retval K_EINVAL `c` or `m` is `NULL`.
 * @retval K_EPERM  Calling task does not own `m`.
 */
int cond_wait(cond_t *c, mutex_t *m);

/**
 * @brief Atomically releases @p m and waits on @p c up to @p timeout_us microseconds.
 *
 * @param[in,out] c          Condition variable.
 * @param[in,out] m          Mutex owned by the calling task.
 * @param[in]     timeout_us Relative timeout in microseconds.
 * @retval K_OK        Signaled before timeout and mutex re-acquired.
 * @retval K_ETIMEDOUT Timeout expired (mutex is still re-acquired before return).
 * @retval K_EINVAL    `c` or `m` is `NULL`.
 * @retval K_EPERM     Calling task does not own `m`.
 * @retval K_EOVERFLOW `timeout_us` overflows tick conversion.
 */
int cond_wait_timeout_us(cond_t *c, mutex_t *m, uint64_t timeout_us);

/**
 * @brief Wakes at most one waiter blocked on @p c.
 *
 * @param[in,out] c Condition variable.
 * @retval K_OK     Waiter woken (or queue empty).
 * @retval K_EINVAL `c` is `NULL`.
 */
int cond_signal(cond_t *c);

/**
 * @brief Wakes all waiters currently blocked on @p c.
 *
 * @param[in,out] c Condition variable.
 * @retval K_OK     All waiters woken.
 * @retval K_EINVAL `c` is `NULL`.
 */
int cond_broadcast(cond_t *c);
#endif /* ENABLE_CONDVAR */

#endif /* ENABLE_SYNC */

#endif /* KERNEL_SYNC_H */
