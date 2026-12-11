/**
 * @file kernel/src/pthread.c
 * @brief POSIX-like threads, mutexes with optional priority inheritance, and condition variables.
 */

#include "pthread.h"
#include "arch.h"
#include "errno.h"
#include "sched.h"

/** @brief Default thread priority assigned by pthread_attr_init() and default pthread_create(). */
#define DEFAULT_THREAD_PRIORITY ((uint8_t)((MAX_PRIORITIES > 17u) ? 16u : ((MAX_PRIORITIES) / 2u)))

int pthread_attr_init(pthread_attr_t *attr)
{
    if (!attr) {
        return EINVAL;
    }
    attr->stack_addr = NULL;
    attr->stack_size = DEFAULT_STACK_SIZE;
    attr->priority   = DEFAULT_THREAD_PRIORITY;
    attr->detached   = PTHREAD_CREATE_JOINABLE;
    return 0;
}

int pthread_attr_destroy(pthread_attr_t *attr)
{
    return attr ? 0 : EINVAL;
}

int pthread_attr_setstack(pthread_attr_t *attr, void *stack_addr, size_t stack_size)
{
    if (!attr || !stack_addr || stack_size < 512u) {
        return EINVAL;
    }
    attr->stack_addr = stack_addr;
    attr->stack_size = stack_size;
    return 0;
}

int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stack_size)
{
    if (!attr || stack_size < 512u) {
        return EINVAL;
    }
    attr->stack_size = stack_size;
    return 0;
}

int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate)
{
    if (!attr || (detachstate != PTHREAD_CREATE_JOINABLE && detachstate != PTHREAD_CREATE_DETACHED)) {
        return EINVAL;
    }
    attr->detached = (uint8_t)detachstate;
    return 0;
}

int pthread_attr_setpriority(pthread_attr_t *attr, uint8_t priority)
{
    if (!attr || priority >= (uint8_t)(MAX_PRIORITIES - 1)) {
        return EINVAL;
    }
    attr->priority = priority;
    return 0;
}

int pthread_create(pthread_t *restrict thread, const pthread_attr_t *restrict attr,
                   void *(*start_routine)(void *), void *restrict arg)
{
    if (!thread || !start_routine) {
        return EINVAL;
    }

    void   *stack_addr = attr ? attr->stack_addr : NULL;
    size_t  stack_size = attr ? attr->stack_size : DEFAULT_STACK_SIZE;
    uint8_t priority   = attr ? attr->priority   : DEFAULT_THREAD_PRIORITY;
    uint8_t detached   = attr ? attr->detached   : PTHREAD_CREATE_JOINABLE;

    return sched_task_create(thread, stack_addr, stack_size, priority,
                             detached, start_routine, arg);
}

_Noreturn void pthread_exit(void *retval)
{
    sched_task_exit(retval);
}

int pthread_join(pthread_t thread, void **retval)
{
#if ENABLE_TASK_JOIN
    return sched_task_join(thread, retval);
#else
    (void)thread;
    (void)retval;
    return ENOSYS;
#endif
}

int pthread_detach(pthread_t thread)
{
    return sched_task_detach(thread);
}

pthread_t pthread_self(void)
{
    task_t *self = sched_current();
    return self ? self->id : 0u;
}

int pthread_yield(void)
{
    sched_yield();
    return 0;
}

/**
 * @brief Releases a locked mutex, restores inherited priority if boosted, and wakes one waiter.
 * @param mutex         Mutex to release.
 * @param self          Currently executing task TCB (from sched_current()).
 * @param allow_resched Non-zero to reschedule immediately on higher-priority wakeup; `0` to defer.
 * @return 0 on success, or EPERM if @p mutex is unlocked or owned by another task.
 * @pre Caller holds arch_irq_lock().
 */
static int mutex_release_locked(pthread_mutex_t *mutex, task_t *self, int allow_resched)
{
    uint8_t self_id = self ? self->id : TASK_NONE;
    if (!mutex->locked || mutex->owner != self_id) {
        return EPERM;
    }

#if MUTEX_PRIORITY_INHERIT
    if (self && self->priority != self->base_priority) {
        sched_set_priority(self, self->base_priority);
    }
#endif

    mutex->locked = 0u;
    mutex->owner  = TASK_NONE;
    if (mutex->wait_head != TASK_NONE) {
        if (allow_resched) {
            sched_wait_wake_one(&mutex->wait_head, &mutex->wait_tail);
        } else {
            sched_wait_wake_one_nosched(&mutex->wait_head, &mutex->wait_tail);
        }
    }
    return 0;
}

int pthread_mutex_init(pthread_mutex_t *restrict mutex,
                       const pthread_mutexattr_t *restrict attr)
{
    if (!mutex) {
        return EINVAL;
    }
    mutex->owner     = TASK_NONE;
    mutex->wait_head = TASK_NONE;
    mutex->wait_tail = TASK_NONE;
    mutex->locked    = 0u;
    mutex->type      = attr ? attr->type : 0u;
    return 0;
}

int pthread_mutex_destroy(pthread_mutex_t *mutex)
{
    if (!mutex) {
        return EINVAL;
    }
    return mutex->locked ? EBUSY : 0;
}

int pthread_mutex_lock(pthread_mutex_t *mutex)
{
    if (!mutex) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    task_t *self = sched_current();
    /* Re-check in a loop because waking does not transfer ownership atomically under preemption. */
    while (mutex->locked) {
#if MUTEX_PRIORITY_INHERIT
        task_t *owner = sched_task(mutex->owner);
        if (owner && self && self->priority < owner->priority) {
            sched_set_priority(owner, self->priority);
        }
#endif
        /* Drops IRQ lock upon sleep and re-acquires below before re-testing mutex->locked. */
        sched_wait_enqueue(&mutex->wait_head, &mutex->wait_tail, key);
        key = arch_irq_lock();
    }

    mutex->locked = 1u;
    mutex->owner  = self ? self->id : TASK_NONE;
    arch_irq_unlock(key);
    return 0;
}

int pthread_mutex_trylock(pthread_mutex_t *mutex)
{
    if (!mutex) {
        return EINVAL;
    }
    uint32_t key = arch_irq_lock();
    if (mutex->locked) {
        arch_irq_unlock(key);
        return EBUSY;
    }
    task_t *self = sched_current();
    mutex->locked = 1u;
    mutex->owner  = self ? self->id : TASK_NONE;
    arch_irq_unlock(key);
    return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    if (!mutex) {
        return EINVAL;
    }
    uint32_t key = arch_irq_lock();
    int rc = mutex_release_locked(mutex, sched_current(), 1);
    arch_irq_unlock(key);
    return rc;
}

#if ENABLE_CONDVAR
int pthread_cond_init(pthread_cond_t *restrict cond,
                      const pthread_condattr_t *restrict attr)
{
    (void)attr;
    if (!cond) {
        return EINVAL;
    }
    cond->wait_head = TASK_NONE;
    cond->wait_tail = TASK_NONE;
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond)
{
    if (!cond) {
        return EINVAL;
    }
    return (cond->wait_head != TASK_NONE) ? EBUSY : 0;
}

int pthread_cond_wait(pthread_cond_t *restrict cond,
                      pthread_mutex_t *restrict mutex)
{
    if (!cond || !mutex) {
        return EINVAL;
    }
    /* Release mutex without rescheduling first so we enqueue on cond before switching. */
    uint32_t key = arch_irq_lock();
    int rc = mutex_release_locked(mutex, sched_current(), 0);
    if (rc != 0) {
        arch_irq_unlock(key);
        return rc;
    }

    sched_wait_enqueue(&cond->wait_head, &cond->wait_tail, key);
    return pthread_mutex_lock(mutex);
}

int pthread_cond_signal(pthread_cond_t *cond)
{
    if (!cond) {
        return EINVAL;
    }
    uint32_t key = arch_irq_lock();
    sched_wait_wake_one(&cond->wait_head, &cond->wait_tail);
    arch_irq_unlock(key);
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond)
{
    if (!cond) {
        return EINVAL;
    }
    uint32_t key = arch_irq_lock();
    sched_wait_wake_all(&cond->wait_head, &cond->wait_tail);
    arch_irq_unlock(key);
    return 0;
}
#endif
