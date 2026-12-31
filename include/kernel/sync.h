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
 * @brief Native kernel mutex with optional lazy 1-hop priority inheritance (`ENABLE_PI`).
 *
 * `owner == TASK_NONE` denotes unlocked; `owner` and `wq` share the first 16-bit
 * halfword for single-instruction atomic fast-path unlock on ARMv7E-M.
 * All-bits-zero (`MUTEX_INITIALIZER` / `.bss`) is a valid unlocked state.
 */
typedef struct __attribute__((aligned(2))) mutex {
    uint8_t owner; /**< Owning task index (`TASK_NONE` when unlocked). */
    waitq_t wq;    /**< Circular FIFO queue of tasks blocked waiting on this mutex. */
#if ENABLE_PI
    uint8_t       pi_linked; /**< Non-zero while linked on owner's `held_mutexes`. */
    struct mutex *next_held; /**< Intrusive list link on owner's `held_mutexes`. */
#endif
} mutex_t;

#ifdef __cplusplus
static_assert(offsetof(mutex_t, owner) == 0u && offsetof(mutex_t, wq) == 1u,
              "mutex_t owner and wq must share the first 16-bit halfword");
static_assert(alignof(mutex_t) >= 2u, "mutex_t must be at least 2-byte aligned");
#if !ENABLE_PI
static_assert(sizeof(mutex_t) == 2u, "mutex_t without PI must be 2 bytes");
#endif
#else
KERNEL_STATIC_ASSERT(offsetof(mutex_t, owner) == 0u && offsetof(mutex_t, wq) == 1u,
               "mutex_t owner and wq must share the first 16-bit halfword");
KERNEL_STATIC_ASSERT(KERNEL_ALIGNOF(mutex_t) >= 2u, "mutex_t must be at least 2-byte aligned");
#if !ENABLE_PI
KERNEL_STATIC_ASSERT(sizeof(mutex_t) == 2u, "mutex_t without PI must be 2 bytes");
#endif
#endif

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

/**
 * @brief Slow path for mutex_lock() handling contention, PI linking/boosting, and runtime checks.
 *
 * @param[in,out] m Mutex to lock.
 * @retval EOK     Mutex acquired.
 * @retval -EINVAL `m` is `NULL` (when `ENABLE_RUNTIME_CHECKS == 1`).
 */
int mutex_lock_slow(mutex_t *m) KERNEL_NONNULL(1);

/**
 * @brief Slow path for mutex_unlock() handling waiters, PI unlinking/restoration, and errors.
 *
 * @param[in,out] m Mutex to unlock.
 * @retval EOK     Mutex released.
 * @retval -EINVAL `m` is `NULL` (when `ENABLE_RUNTIME_CHECKS == 1`).
 * @retval -EPERM  Mutex is not locked by the calling task.
 */
int mutex_unlock_slow(mutex_t *m) KERNEL_NONNULL(1);

#if TARGET_ARMV7EM && !ENABLE_RUNTIME_CHECKS
/** @brief Cached current task slot ID (`0` when idle or before sched_start()). */
extern uint8_t sched_cur_id;

/**
 * @brief Lock-free ARMv7E-M fast path for mutex_lock() using `LDREXB`/`STREXB`.
 *
 * Avoids `BASEPRI` masking, `ISB`, and `held_mutexes` manipulation on uncontended locks.
 *
 * @param[in,out] m Mutex to lock (non-null).
 * @retval EOK Mutex acquired (or result of mutex_lock_slow()).
 */
KERNEL_NONNULL(1)
static inline int mutex_lock_fast(mutex_t *m)
{
    uint8_t self_id = sched_cur_id;
    if (self_id != 0u) {
        for (;;) {
            uint32_t cur;
            uint32_t fail;
            __asm__ volatile("ldrexb %0, [%1]" : "=r"(cur) : "r"(&m->owner) : "memory");
            if (cur != 0u) {
                __asm__ volatile("clrex" ::: "memory");
                break;
            }
            __asm__ volatile("strexb %0, %1, [%2]"
                             : "=&r"(fail)
                             : "r"((uint32_t)self_id), "r"(&m->owner)
                             : "memory");
            if (fail == 0u) {
                __atomic_signal_fence(__ATOMIC_ACQUIRE);
                return EOK;
            }
        }
    }
    return mutex_lock_slow(m);
}

/**
 * @brief Lock-free ARMv7E-M fast path for mutex_unlock() using `LDREXH`/`STREXH`.
 *
 * Atomically checks `owner == self_id && wq.tail == 0` over the shared 16-bit halfword
 * and clears `owner` to `0` without `BASEPRI` masking or `ISB`. Using `LDREXH`/`STREXH`
 * prevents a preemption between checking `wq.tail` and clearing `owner` from stranding
 * a newly queued waiter.
 *
 * @param[in,out] m Mutex to unlock (non-null).
 * @retval EOK    Mutex released.
 * @retval -EPERM Result of mutex_unlock_slow() on ownership mismatch.
 */
KERNEL_NONNULL(1)
static inline int mutex_unlock_fast(mutex_t *m)
{
    __atomic_signal_fence(__ATOMIC_RELEASE);
    uint8_t self_id = sched_cur_id;
    if (self_id != 0u
#if ENABLE_PI
        && __atomic_load_n(&m->pi_linked, __ATOMIC_RELAXED) == 0u
#endif
    ) {
        for (;;) {
            uint32_t state;
            uint32_t fail;
            __asm__ volatile("ldrexh %0, [%1]" : "=r"(state) : "r"(m) : "memory");
            if (state != (uint32_t)self_id) {
                __asm__ volatile("clrex" ::: "memory");
                break;
            }
            __asm__ volatile("strexh %0, %1, [%2]"
                             : "=&r"(fail)
                             : "r"(0u), "r"(m)
                             : "memory");
            if (fail == 0u) {
                return EOK;
            }
        }
    }
    return mutex_unlock_slow(m);
}

#define mutex_lock(m)   mutex_lock_fast(m)
#define mutex_unlock(m) mutex_unlock_fast(m)
#endif /* TARGET_ARMV7EM && !ENABLE_RUNTIME_CHECKS */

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
