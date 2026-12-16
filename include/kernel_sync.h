/**
 * @file kernel/include/kernel_sync.h
 * @brief Native kernel mutexes (with nested priority inheritance) and condition variables.
 */

#ifndef KERNEL_SYNC_H
#define KERNEL_SYNC_H

#include "kernel_config.h"
#include "kernel_status.h"
#include "sync_storage.h"
#include "sched.h"
#include <stdint.h>
#include <stddef.h>

#if ENABLE_SYNC

/** @brief Default non-recursive mutex type. */
#define MUTEX_NORMAL 0u

/** @brief Kernel handle aliases the exact opaque type allocated by applications. */
typedef struct mutex mutex_t;
typedef struct cond cond_t;

#define MUTEX_STATE_OFFSET (sizeof(void *) * (MUTEX_PRIORITY_INHERIT ? 1u : 0u))
#define MUTEX_OWNER_OFFSET (MUTEX_STATE_OFFSET + 0u)
#define MUTEX_HEAD_OFFSET  (MUTEX_STATE_OFFSET + 1u)
#define MUTEX_TAIL_OFFSET  (MUTEX_STATE_OFFSET + 2u)
#define MUTEX_LOCKED_OFFSET (MUTEX_STATE_OFFSET + 3u)
#define MUTEX_TYPE_OFFSET   (MUTEX_STATE_OFFSET + 4u)
#define MUTEX_READY_OFFSET  (MUTEX_STATE_OFFSET + 5u)
#define COND_HEAD_OFFSET 0u
#define COND_TAIL_OFFSET 1u
#define COND_READY_OFFSET 2u

/** @brief Copies object representations without creating incompatible lvalues. */
static inline void sync_storage_copy(void *dst, const void *src, size_t size)
{
    unsigned char *out = dst;
    const unsigned char *in = src;
    for (size_t i = 0; i < size; ++i) {
        out[i] = in[i];
    }
}

/** @brief Reads one byte from opaque storage. */
static inline uint8_t sync_storage_get(const unsigned char *storage, size_t offset)
{
    uint8_t value;
    sync_storage_copy(&value, storage + offset, sizeof(value));
    return value;
}

/** @brief Writes one byte into opaque storage. */
static inline void sync_storage_set(unsigned char *storage, size_t offset, uint8_t value)
{
    sync_storage_copy(storage + offset, &value, sizeof(value));
}

/** @brief Reads the initialized marker for a mutex. */
static inline int mutex_is_initialized(const mutex_t *m)
{
    return sync_storage_get(m->storage, MUTEX_READY_OFFSET) == 1u;
}

/** @brief Reads a mutex field from its opaque byte representation. */
static inline uint8_t mutex_field(const mutex_t *m, size_t offset)
{
    return sync_storage_get(m->storage, offset);
}

/** @brief Writes a mutex field into its opaque byte representation. */
static inline void mutex_field_set(mutex_t *m, size_t offset, uint8_t value)
{
    sync_storage_set(m->storage, offset, value);
}

/** @brief Reads one condition-variable field from opaque storage. */
static inline uint8_t cond_field(const cond_t *c, size_t offset)
{
    return sync_storage_get(c->storage, offset);
}

/** @brief Writes one condition-variable field into opaque storage. */
static inline void cond_field_set(cond_t *c, size_t offset, uint8_t value)
{
    sync_storage_set(c->storage, offset, value);
}

#if MUTEX_PRIORITY_INHERIT
/** @brief Reads the typed linked-mutex pointer representation. */
static inline mutex_t *mutex_next_held(const mutex_t *m)
{
    mutex_t *next;
    sync_storage_copy(&next, m->storage, sizeof(next));
    return next;
}

/** @brief Writes a typed linked-mutex pointer representation. */
static inline void mutex_next_held_set(mutex_t *m, mutex_t *next)
{
    sync_storage_copy(m->storage, &next, sizeof(next));
}
#endif

#if MUTEX_PRIORITY_INHERIT
/** @brief Static zero initializer; the first operation performs typed initialization. */
#define MUTEX_INITIALIZER { { 0u } }
#else
/** @brief Static zero initializer; the first operation performs typed initialization. */
#define MUTEX_INITIALIZER { { 0u } }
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
/** @brief Static zero initializer; the first operation initializes queue state. */
#define COND_INITIALIZER { { 0u } }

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
