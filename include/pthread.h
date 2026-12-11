/**
 * @file kernel/include/pthread.h
 * @brief Compact POSIX-style threads, mutexes, and condition variables backed by the kernel scheduler.
 */

#ifndef PTHREAD_H
#define PTHREAD_H

#include <stddef.h>
#include <stdint.h>

/** @brief Thread identifier storing the kernel task slot ID (`1..MAX_TASKS-1`). */
typedef uint16_t pthread_t;

/**
 * @brief Thread creation attributes object.
 */
typedef struct {
    void    *stack_addr; /**< Explicit stack buffer base (`NULL` selects pooled `DEFAULT_STACK_SIZE`). */
    size_t   stack_size; /**< Stack size in bytes (`>= 512`; defaults to `DEFAULT_STACK_SIZE`). */
    uint8_t  priority;   /**< Thread priority in `[0, MAX_PRIORITIES - 2]` (`0` = highest; defaults to `DEFAULT_THREAD_PRIORITY`). */
    uint8_t  detached;   /**< Detach state (`PTHREAD_CREATE_JOINABLE` or `PTHREAD_CREATE_DETACHED`). */
} pthread_attr_t;

/**
 * @brief Mutual exclusion lock with optional priority inheritance (`MUTEX_PRIORITY_INHERIT`).
 */
typedef struct {
    uint8_t owner;     /**< Owning task slot ID (`TASK_NONE` / `0xFFu` when unlocked). */
    uint8_t wait_head; /**< Head task slot index of the FIFO waiter queue (`0xFFu` when empty). */
    uint8_t wait_tail; /**< Tail task slot index of the FIFO waiter queue (`0xFFu` when empty). */
    uint8_t locked;    /**< Lock state (`0` = unlocked, `1` = locked). */
    uint8_t type;      /**< Mutex type attribute copied from `pthread_mutexattr_t`. */
} pthread_mutex_t;

/**
 * @brief Mutex attribute object.
 */
typedef struct {
    uint8_t type; /**< Mutex type value stored into `pthread_mutex_t::type`. */
} pthread_mutexattr_t;

/**
 * @brief Condition variable synchronization primitive.
 */
typedef struct {
    uint8_t wait_head; /**< Head task slot index of the FIFO waiter queue (`0xFFu` when empty). */
    uint8_t wait_tail; /**< Tail task slot index of the FIFO waiter queue (`0xFFu` when empty). */
} pthread_cond_t;

/**
 * @brief Condition variable attribute object (placeholder; unused by pthread_cond_init()).
 */
typedef struct {
    uint8_t unused; /**< Reserved unused field. */
} pthread_condattr_t;

/** @brief Detach state value creating a joinable thread (resources reclaimed via pthread_join()). */
#define PTHREAD_CREATE_JOINABLE 0
/** @brief Detach state value creating a detached thread (resources reclaimed on exit). */
#define PTHREAD_CREATE_DETACHED 1

/** @brief Static initializer for an unlocked `pthread_mutex_t` (`TASK_NONE` owner/waiters). */
#define PTHREAD_MUTEX_INITIALIZER { 0xFFu, 0xFFu, 0xFFu, 0u, 0u }
/** @brief Static initializer for an empty `pthread_cond_t` (`TASK_NONE` waiters). */
#define PTHREAD_COND_INITIALIZER  { 0xFFu, 0xFFu }

/** @brief Defines and statically initializes an unlocked `pthread_mutex_t` named `name`. */
#define MUTEX_DEFINE(name) pthread_mutex_t name = PTHREAD_MUTEX_INITIALIZER
/** @brief Defines and statically initializes an empty `pthread_cond_t` named `name`. */
#define COND_DEFINE(name)  pthread_cond_t name = PTHREAD_COND_INITIALIZER

/**
 * @brief Initializes thread attributes with default stack size, priority, and joinability.
 *
 * Sets `stack_addr = NULL`, `stack_size = DEFAULT_STACK_SIZE`, `priority = DEFAULT_THREAD_PRIORITY`
 * (`16` when `MAX_PRIORITIES > 17`, else `MAX_PRIORITIES / 2`), and `detached = PTHREAD_CREATE_JOINABLE`.
 *
 * @param[out] attr Thread attributes object to initialize.
 * @retval 0      Attributes initialized.
 * @retval EINVAL `attr` is `NULL`.
 */
int pthread_attr_init(pthread_attr_t *attr);

/**
 * @brief Destroys a thread attributes object.
 *
 * @param[in,out] attr Thread attributes object to destroy.
 * @retval 0      Success.
 * @retval EINVAL `attr` is `NULL`.
 */
int pthread_attr_destroy(pthread_attr_t *attr);

/**
 * @brief Sets an explicit stack buffer and size in thread attributes.
 *
 * @param[in,out] attr       Thread attributes object.
 * @param[in]     stack_addr Base address of caller-allocated stack buffer (non-`NULL`).
 * @param[in]     stack_size Stack buffer size in bytes (must be `>= 512`).
 * @retval 0      Stack attributes updated.
 * @retval EINVAL `attr` or `stack_addr` is `NULL`, or `stack_size < 512`.
 */
int pthread_attr_setstack(pthread_attr_t *attr, void *stack_addr, size_t stack_size);

/**
 * @brief Sets stack size in bytes in thread attributes.
 *
 * @param[in,out] attr       Thread attributes object.
 * @param[in]     stack_size Stack size in bytes (must be `>= 512`).
 * @retval 0      Stack size updated.
 * @retval EINVAL `attr` is `NULL` or `stack_size < 512`.
 */
int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stack_size);

/**
 * @brief Sets thread detach state (`PTHREAD_CREATE_JOINABLE` or `PTHREAD_CREATE_DETACHED`).
 *
 * @param[in,out] attr        Thread attributes object.
 * @param[in]     detachstate `PTHREAD_CREATE_JOINABLE` or `PTHREAD_CREATE_DETACHED`.
 * @retval 0      Detach state updated.
 * @retval EINVAL `attr` is `NULL` or `detachstate` is invalid.
 */
int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate);

/**
 * @brief Sets thread priority in thread attributes (KokoOS extension).
 *
 * @param[in,out] attr     Thread attributes object.
 * @param[in]     priority Priority in `[0, MAX_PRIORITIES - 2]` (`0` = highest).
 * @retval 0      Priority updated.
 * @retval EINVAL `attr` is `NULL` or `priority >= MAX_PRIORITIES - 1`.
 */
int pthread_attr_setpriority(pthread_attr_t *attr, uint8_t priority);

/**
 * @brief Creates a new thread backed by sched_task_create().
 *
 * When `attr` is `NULL`, uses `DEFAULT_STACK_SIZE` from the dynamic pool, default priority
 * (`16` when `MAX_PRIORITIES > 17`, else `MAX_PRIORITIES / 2`), and `PTHREAD_CREATE_JOINABLE`.
 *
 * @param[out] thread        Receives the created thread ID (`1..MAX_TASKS-1`).
 * @param[in]  attr          Optional thread attributes (`NULL` for defaults).
 * @param[in]  start_routine Thread entry function (must not be `NULL`).
 * @param[in]  arg           Opaque argument passed to `start_routine`.
 * @retval 0      Thread created and scheduled.
 * @retval EINVAL `thread` or `start_routine` is `NULL`, or `attr` contains invalid parameters.
 * @retval EAGAIN Dynamic task pool (`MAX_DYNAMIC_TASKS`) or `task_slots[]` exhausted.
 * @note Safe before sched_start() and in task context; not ISR-safe.
 */
int pthread_create(pthread_t *restrict thread, const pthread_attr_t *restrict attr,
                   void *(*start_routine)(void *), void *restrict arg);

/**
 * @brief Terminates the calling thread and passes `retval` to pthread_join().
 *
 * @param[in] retval Exit pointer made available to joiners (ignored if detached or `ENABLE_TASK_JOIN == 0`).
 * @pre Must be called from a running thread context (not ISR).
 */
_Noreturn void pthread_exit(void *retval);

/**
 * @brief Waits for `thread` to terminate and optionally retrieves its exit value.
 *
 * Requires `ENABLE_TASK_JOIN` to be non-zero; otherwise returns `ENOSYS`.
 *
 * @param[in]  thread Target thread ID (`1..MAX_TASKS-1`).
 * @param[out] retval Optional pointer receiving the thread's exit value; may be `NULL`.
 * @retval 0      Thread exited and its slot was reclaimed.
 * @retval EINVAL Invalid/unused/self/detached thread ID, or another joiner is already waiting.
 * @retval ENOSYS Compiled with `ENABLE_TASK_JOIN == 0`.
 * @note May block until `thread` exits; must be called from task context (not ISR-safe).
 */
int pthread_join(pthread_t thread, void **retval);

/**
 * @brief Marks `thread` as detached so its slot is reclaimed automatically on exit.
 *
 * If `ENABLE_TASK_JOIN` is non-zero and `thread` is already `TASK_DEAD`, its slot
 * is reclaimed immediately.
 *
 * @param[in] thread Target thread ID (`1..MAX_TASKS-1`).
 * @retval 0      Thread detached (or reaped if already exited).
 * @retval EINVAL Invalid or unused `thread` ID.
 * @retval EBUSY  Another thread is already blocked in pthread_join() on `thread` (`ENABLE_TASK_JOIN != 0`).
 * @note Safe in task context.
 */
int pthread_detach(pthread_t thread);

/**
 * @brief Returns the calling thread's ID.
 *
 * @return Task slot ID of the calling thread, or `0` before sched_start() or in idle context.
 * @note Safe in task and ISR contexts.
 */
pthread_t pthread_self(void);

/**
 * @brief Yields the CPU to another ready thread via sched_yield().
 *
 * @return Always returns `0`.
 * @pre Must be called from task context after sched_start() (not ISR-safe).
 */
int pthread_yield(void);

/**
 * @brief Initializes a mutex in the unlocked state.
 *
 * @param[out] mutex Mutex object to initialize.
 * @param[in]  attr  Optional mutex attributes (`NULL` sets `type = 0`).
 * @retval 0      Mutex initialized.
 * @retval EINVAL `mutex` is `NULL`.
 */
int pthread_mutex_init(pthread_mutex_t *restrict mutex,
                       const pthread_mutexattr_t *restrict attr);

/**
 * @brief Destroys an unlocked mutex.
 *
 * @param[in,out] mutex Mutex object to destroy.
 * @retval 0      Mutex is unlocked and safe to discard.
 * @retval EINVAL `mutex` is `NULL`.
 * @retval EBUSY  Mutex is currently locked.
 */
int pthread_mutex_destroy(pthread_mutex_t *mutex);

/**
 * @brief Acquires a mutex, blocking the calling thread if already held.
 *
 * When `MUTEX_PRIORITY_INHERIT` is non-zero and the caller has higher priority
 * (`<`) than the current owner, boosts the owner's priority until unlock.
 *
 * @param[in,out] mutex Mutex to lock.
 * @retval 0      Mutex acquired by the calling thread.
 * @retval EINVAL `mutex` is `NULL`.
 * @note May block (`TASK_BLOCKED`); must be called from task context (not ISR-safe).
 *       Self-deadlocks if called recursively by the current owner.
 */
int pthread_mutex_lock(pthread_mutex_t *mutex);

/**
 * @brief Attempts to acquire a mutex without blocking.
 *
 * @param[in,out] mutex Mutex to lock.
 * @retval 0      Mutex acquired by the calling thread.
 * @retval EINVAL `mutex` is `NULL`.
 * @retval EBUSY  Mutex is already locked.
 * @note Non-blocking; acquires arch_irq_lock() briefly.
 */
int pthread_mutex_trylock(pthread_mutex_t *mutex);

/**
 * @brief Releases a mutex held by the calling thread.
 *
 * When `MUTEX_PRIORITY_INHERIT` is non-zero, restores the caller's priority to
 * `base_priority`, then wakes the first task waiting on the mutex (if any).
 *
 * @param[in,out] mutex Mutex to unlock.
 * @retval 0      Mutex released.
 * @retval EINVAL `mutex` is `NULL`.
 * @retval EPERM  Mutex is not locked or not owned by the calling thread.
 * @note Safe in task context after sched_start().
 */
int pthread_mutex_unlock(pthread_mutex_t *mutex);

/**
 * @brief Initializes a condition variable.
 *
 * @param[out] cond Condition variable to initialize.
 * @param[in]  attr Optional attributes (currently ignored).
 * @retval 0      Condition variable initialized.
 * @retval EINVAL `cond` is `NULL`.
 * @note Implementation requires `ENABLE_CONDVAR != 0`.
 */
int pthread_cond_init(pthread_cond_t *restrict cond,
                      const pthread_condattr_t *restrict attr);

/**
 * @brief Destroys a condition variable with no waiting threads.
 *
 * @param[in,out] cond Condition variable to destroy.
 * @retval 0      Condition variable has no waiters and may be discarded.
 * @retval EINVAL `cond` is `NULL`.
 * @retval EBUSY  One or more threads are currently blocked on `cond`.
 * @note Implementation requires `ENABLE_CONDVAR != 0`.
 */
int pthread_cond_destroy(pthread_cond_t *cond);

/**
 * @brief Atomically unlocks `mutex` and blocks on `cond`, then re-locks `mutex` on wakeup.
 *
 * Releases `mutex` under `arch_irq_lock()`, enqueues the calling task on `cond`,
 * and re-acquires `mutex` via pthread_mutex_lock() before returning.
 *
 * @param[in,out] cond  Condition variable to wait on.
 * @param[in,out] mutex Mutex currently owned by the calling thread.
 * @retval 0      Awakened and `mutex` re-acquired.
 * @retval EINVAL `cond` or `mutex` is `NULL`.
 * @retval EPERM  `mutex` is not locked or not owned by the calling thread.
 * @note Blocking call; must be called from task context (not ISR-safe).
 *       Implementation requires `ENABLE_CONDVAR != 0`.
 */
int pthread_cond_wait(pthread_cond_t *restrict cond,
                      pthread_mutex_t *restrict mutex);

/**
 * @brief Wakes the first thread waiting on `cond`.
 *
 * @param[in,out] cond Condition variable to signal.
 * @retval 0      Success (whether or not any thread was waiting).
 * @retval EINVAL `cond` is `NULL`.
 * @note Acquires arch_irq_lock(). May trigger reschedule if a higher-priority waiter wakes.
 *       Implementation requires `ENABLE_CONDVAR != 0`.
 */
int pthread_cond_signal(pthread_cond_t *cond);

/**
 * @brief Wakes all threads waiting on `cond`.
 *
 * @param[in,out] cond Condition variable to broadcast.
 * @retval 0      Success (whether or not any threads were waiting).
 * @retval EINVAL `cond` is `NULL`.
 * @note Acquires arch_irq_lock(). May trigger reschedule if any higher-priority waiter wakes.
 *       Implementation requires `ENABLE_CONDVAR != 0`.
 */
int pthread_cond_broadcast(pthread_cond_t *cond);

#endif /* PTHREAD_H */
