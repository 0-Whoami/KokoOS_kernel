/**
 * @file kernel/modules/sync.c
 * @brief Native kernel mutexes (with multi-mutex priority inheritance) and condition variables.
 */

#include "../src/sched_internal.h"
#include "arch.h"
#include "kernel_sync.h"

#if ENABLE_SYNC

/**
 * @brief Records ownership of @p m on @p self and pushes onto `held_mutexes`.
 */
static void mutex_acquire_locked(mutex_t *m, task_t *self)
{
    m->locked = 1u;
    m->owner  = self ? self->id : TASK_NONE;
#if MUTEX_PRIORITY_INHERIT
    if (self) {
        m->next_held       = self->held_mutexes;
        self->held_mutexes = m;
    } else {
        m->next_held = NULL;
    }
#endif
}

#if MUTEX_PRIORITY_INHERIT
/**
 * @brief Unlinks @p m from @p self's `held_mutexes` list and recomputes effective priority.
 *
 * Scans all remaining held mutexes and their waiter queues so nested mutex unlocks
 * retain the highest waiter priority across remaining held mutexes rather than
 * dropping prematurely to `base_priority`.
 */
static void mutex_restore_priority_locked(mutex_t *m, task_t *self)
{
    if (!self) {
        return;
    }
    mutex_t **pp = &self->held_mutexes;
    while (*pp) {
        if (*pp == m) {
            *pp          = m->next_held;
            m->next_held = NULL;
            break;
        }
        pp = &(*pp)->next_held;
    }

    uint8_t best_prio = self->base_priority;
    for (mutex_t *held = self->held_mutexes; held != NULL; held = held->next_held) {
        for (uint8_t wid = held->wait_head; wid != TASK_NONE;) {
            task_t *w = sched_task(wid);
            if (!w) {
                break;
            }
            if (w->priority < best_prio) {
                best_prio = w->priority;
            }
            wid = w->next;
        }
    }
    if (self->priority != best_prio) {
        sched_set_priority(self, best_prio);
    }
}
#endif

/**
 * @brief Releases @p m, updates inherited priority, and wakes one waiter.
 */
static int mutex_release_locked(mutex_t *m, task_t *self, int allow_resched)
{
    uint8_t self_id = self ? self->id : TASK_NONE;
    if (!m->locked || m->owner != self_id) {
        return K_EPERM;
    }

#if MUTEX_PRIORITY_INHERIT
    mutex_restore_priority_locked(m, self);
#endif

    m->locked = 0u;
    m->owner  = TASK_NONE;
    if (m->wait_head != TASK_NONE) {
        if (allow_resched) {
            sched_wait_wake_one(&m->wait_head, &m->wait_tail);
        } else {
            sched_wait_wake_one_nosched(&m->wait_head, &m->wait_tail);
        }
    }
    return K_OK;
}

int mutex_init(mutex_t *m)
{
    if (!m) {
        return K_EINVAL;
    }
#if MUTEX_PRIORITY_INHERIT
    m->next_held = NULL;
#endif
    m->owner     = TASK_NONE;
    m->wait_head = TASK_NONE;
    m->wait_tail = TASK_NONE;
    m->locked    = 0u;
    m->type      = MUTEX_NORMAL;
    return K_OK;
}

int mutex_destroy(mutex_t *m)
{
    if (!m) {
        return K_EINVAL;
    }
    return m->locked ? K_EBUSY : K_OK;
}

int mutex_lock(mutex_t *m)
{
    if (!m) {
        return K_EINVAL;
    }

    uint32_t key  = arch_irq_lock();
    task_t  *self = sched_current();
    while (m->locked) {
#if MUTEX_PRIORITY_INHERIT
        task_t *owner = sched_task(m->owner);
        if (owner && self && self->priority < owner->priority) {
            sched_set_priority(owner, self->priority);
        }
#endif
        sched_wait_enqueue(&m->wait_head, &m->wait_tail, key);
        key = arch_irq_lock();
    }

    mutex_acquire_locked(m, self);
    arch_irq_unlock(key);
    return K_OK;
}

int mutex_trylock(mutex_t *m)
{
    if (!m) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    if (m->locked) {
        arch_irq_unlock(key);
        return K_EBUSY;
    }
    mutex_acquire_locked(m, sched_current());
    arch_irq_unlock(key);
    return K_OK;
}

int mutex_unlock(mutex_t *m)
{
    if (!m) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    int      rc  = mutex_release_locked(m, sched_current(), 1);
    arch_irq_unlock(key);
    return rc;
}

#if ENABLE_CONDVAR
int cond_init(cond_t *c)
{
    if (!c) {
        return K_EINVAL;
    }
    c->wait_head = TASK_NONE;
    c->wait_tail = TASK_NONE;
    return K_OK;
}

int cond_destroy(cond_t *c)
{
    if (!c) {
        return K_EINVAL;
    }
    return (c->wait_head != TASK_NONE) ? K_EBUSY : K_OK;
}

int cond_wait(cond_t *c, mutex_t *m)
{
    if (!c || !m) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    int      rc  = mutex_release_locked(m, sched_current(), 0);
    if (rc != K_OK) {
        arch_irq_unlock(key);
        return rc;
    }
    sched_wait_enqueue(&c->wait_head, &c->wait_tail, key);
    return mutex_lock(m);
}

int cond_wait_timeout_us(cond_t *c, mutex_t *m, uint64_t timeout_us)
{
    if (!c || !m) {
        return K_EINVAL;
    }
    uint64_t ticks = 0ULL;
    int      trc   = time_us_to_ticks(timeout_us, &ticks);
    if (trc != K_OK) {
        return trc;
    }

    uint32_t key = arch_irq_lock();
    uint64_t now = arch_counter_read();
    if (ticks > UINT64_MAX - now) {
        arch_irq_unlock(key);
        return K_EOVERFLOW;
    }
    int rc = mutex_release_locked(m, sched_current(), 0);
    if (rc != K_OK) {
        arch_irq_unlock(key);
        return rc;
    }

    int wrc = sched_wait_enqueue_until(&c->wait_head, &c->wait_tail, now + ticks, key);
    (void)mutex_lock(m);
    return wrc;
}

int cond_signal(cond_t *c)
{
    if (!c) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    sched_wait_wake_one(&c->wait_head, &c->wait_tail);
    arch_irq_unlock(key);
    return K_OK;
}

int cond_broadcast(cond_t *c)
{
    if (!c) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    sched_wait_wake_all(&c->wait_head, &c->wait_tail);
    arch_irq_unlock(key);
    return K_OK;
}
#endif /* ENABLE_CONDVAR */

#endif /* ENABLE_SYNC */
