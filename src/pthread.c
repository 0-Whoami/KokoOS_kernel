#include "pthread.h"
#include "arch.h"
#include "errno.h"
#include "sched.h"

#define DEFAULT_THREAD_PRIORITY 16u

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
    return sched_task_join(thread, retval);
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

int pthread_mutex_init(pthread_mutex_t *restrict mutex,
                       const pthread_mutexattr_t *restrict attr)
{
    if (!mutex) {
        return EINVAL;
    }
    mutex->owner     = NULL;
    mutex->wait_head = NULL;
    mutex->wait_tail = NULL;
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
    while (mutex->locked) {
#if MUTEX_PRIORITY_INHERIT
        task_t *owner = (task_t *)mutex->owner;
        if (owner && self && self->priority < owner->priority) {
            sched_set_priority(owner, self->priority);
        }
#endif
        sched_wait_enqueue((task_t **)&mutex->wait_head,
                           (task_t **)&mutex->wait_tail, key);
        key = arch_irq_lock();
    }

    mutex->locked = 1u;
    mutex->owner  = self;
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
    mutex->locked = 1u;
    mutex->owner  = sched_current();
    arch_irq_unlock(key);
    return 0;
}

int pthread_mutex_unlock(pthread_mutex_t *mutex)
{
    if (!mutex) {
        return EINVAL;
    }
    uint32_t key = arch_irq_lock();
    task_t *self = sched_current();
    if (!mutex->locked || mutex->owner != self) {
        arch_irq_unlock(key);
        return EPERM;
    }

#if MUTEX_PRIORITY_INHERIT
    if (self && self->priority != self->base_priority) {
        sched_set_priority(self, self->base_priority);
    }
#endif

    mutex->locked = 0u;
    mutex->owner  = NULL;
    sched_wait_wake_one((task_t **)&mutex->wait_head,
                        (task_t **)&mutex->wait_tail);
    arch_irq_unlock(key);
    return 0;
}

int pthread_cond_init(pthread_cond_t *restrict cond,
                      const pthread_condattr_t *restrict attr)
{
    (void)attr;
    if (!cond) {
        return EINVAL;
    }
    cond->wait_head = NULL;
    cond->wait_tail = NULL;
    return 0;
}

int pthread_cond_destroy(pthread_cond_t *cond)
{
    if (!cond) {
        return EINVAL;
    }
    return cond->wait_head ? EBUSY : 0;
}

int pthread_cond_wait(pthread_cond_t *restrict cond,
                      pthread_mutex_t *restrict mutex)
{
    if (!cond || !mutex) {
        return EINVAL;
    }
    uint32_t key = arch_irq_lock();
    task_t *self = sched_current();
    if (!mutex->locked || mutex->owner != self) {
        arch_irq_unlock(key);
        return EPERM;
    }

#if MUTEX_PRIORITY_INHERIT
    if (self && self->priority != self->base_priority) {
        sched_set_priority(self, self->base_priority);
    }
#endif
    mutex->locked = 0u;
    mutex->owner  = NULL;
    sched_wait_wake_one((task_t **)&mutex->wait_head,
                        (task_t **)&mutex->wait_tail);

    sched_wait_enqueue((task_t **)&cond->wait_head,
                       (task_t **)&cond->wait_tail, key);
    return pthread_mutex_lock(mutex);
}

int pthread_cond_signal(pthread_cond_t *cond)
{
    if (!cond) {
        return EINVAL;
    }
    uint32_t key = arch_irq_lock();
    sched_wait_wake_one((task_t **)&cond->wait_head,
                        (task_t **)&cond->wait_tail);
    arch_irq_unlock(key);
    return 0;
}

int pthread_cond_broadcast(pthread_cond_t *cond)
{
    if (!cond) {
        return EINVAL;
    }
    uint32_t key = arch_irq_lock();
    sched_wait_wake_all((task_t **)&cond->wait_head,
                        (task_t **)&cond->wait_tail);
    arch_irq_unlock(key);
    return 0;
}
