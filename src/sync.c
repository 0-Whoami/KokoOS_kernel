/**
 * @file kernel/src/sync.c
 * @brief Native kernel mutexes (with multi-mutex priority inheritance) and condition variables.
 */

#include "sched_internal.h"
#include <kernel/internal/arch.h>
#include <kernel/sync.h>

#if ENABLE_SYNC

_Static_assert(TASK_NONE == 0u, "Zero-initialized sync structs require TASK_NONE == 0");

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
    mutex_t *previous = NULL;
    for (mutex_t *held = self->held_mutexes; held != NULL;) {
        mutex_t *next = held->next_held;
        if (held == m) {
            if (previous) {
                previous->next_held = next;
            } else {
                self->held_mutexes = next;
            }
            m->next_held = NULL;
            break;
        }
        previous = held;
        held     = next;
    }

    uint8_t best_prio = self->base_priority;
    if (self->priority == best_prio) {
        return;
    }
    for (mutex_t *held = self->held_mutexes; held != NULL; held = held->next_held) {
        for (uint8_t wid = held->head; wid != TASK_NONE;) {
            task_t *w = sched_slots[wid];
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
        return -EPERM;
    }

#if MUTEX_PRIORITY_INHERIT
    mutex_restore_priority_locked(m, self);
#endif

    m->locked = 0u;
    m->owner  = TASK_NONE;
    if (m->head != TASK_NONE) {
        if (allow_resched) {
            sched_wait_wake_one(&m->head, &m->tail);
        } else {
            sched_wait_wake_one_nosched(&m->head, &m->tail);
        }
    }
    return EOK;
}

int mutex_init(mutex_t *m)
{
    if (!m) {
        return -EINVAL;
    }
    *m = (mutex_t){ 0 };
    return EOK;
}

int mutex_destroy(mutex_t *m)
{
    if (!m) {
        return -EINVAL;
    }
    uint32_t key = arch_irq_lock();
    int      rc  = m->locked ? -EBUSY : EOK;
    arch_irq_unlock(key);
    return rc;
}

int mutex_lock(mutex_t *m)
{
    if (!m) {
        return -EINVAL;
    }

    uint32_t key  = arch_irq_lock();
    task_t  *self = sched_current();
    while (m->locked) {
#if MUTEX_PRIORITY_INHERIT
        task_t *owner = (m->owner != TASK_NONE) ? sched_slots[m->owner] : NULL;
        if (owner && self && self->priority < owner->priority) {
            sched_set_priority(owner, self->priority);
        }
#endif
        sched_wait_enqueue(&m->head, &m->tail, key);
        key = arch_irq_lock();
    }

    mutex_acquire_locked(m, self);
    arch_irq_unlock(key);
    return EOK;
}

int mutex_trylock(mutex_t *m)
{
    if (!m) {
        return -EINVAL;
    }
    uint32_t key = arch_irq_lock();
    if (m->locked) {
        arch_irq_unlock(key);
        return -EBUSY;
    }
    mutex_acquire_locked(m, sched_current());
    arch_irq_unlock(key);
    return EOK;
}

int mutex_unlock(mutex_t *m)
{
    if (!m) {
        return -EINVAL;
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
        return -EINVAL;
    }
    c->head = TASK_NONE;
    c->tail = TASK_NONE;
    return EOK;
}

int cond_destroy(cond_t *c)
{
    if (!c) {
        return -EINVAL;
    }
    uint32_t key = arch_irq_lock();
    int      rc  = (c->head != TASK_NONE) ? -EBUSY : EOK;
    arch_irq_unlock(key);
    return rc;
}

int cond_wait(cond_t *c, mutex_t *m)
{
    if (!c || !m) {
        return -EINVAL;
    }
    uint32_t key = arch_irq_lock();
    int      rc  = mutex_release_locked(m, sched_current(), 0);
    if (rc != EOK) {
        arch_irq_unlock(key);
        return rc;
    }
    sched_wait_enqueue(&c->head, &c->tail, key);
    return mutex_lock(m);
}

int cond_wait_timeout_us(cond_t *c, mutex_t *m, uint64_t timeout_us)
{
    if (!c || !m) {
        return -EINVAL;
    }
    uint64_t ticks = 0ULL;
    int      trc   = time_us_to_ticks(timeout_us, &ticks);
    if (trc != EOK) {
        return trc;
    }

    uint32_t key = arch_irq_lock();
    uint64_t now = arch_counter_read();
    if (ticks > UINT64_MAX - now) {
        arch_irq_unlock(key);
        return -EOVERFLOW;
    }
    int rc = mutex_release_locked(m, sched_current(), 0);
    if (rc != EOK) {
        arch_irq_unlock(key);
        return rc;
    }

    int wrc = sched_wait_enqueue_until(&c->head, &c->tail, now + ticks, key);
    (void)mutex_lock(m);
    return wrc;
}

int cond_signal(cond_t *c)
{
    if (!c) {
        return -EINVAL;
    }
    uint32_t key = arch_irq_lock();
    sched_wait_wake_one(&c->head, &c->tail);
    arch_irq_unlock(key);
    return EOK;
}

int cond_broadcast(cond_t *c)
{
    if (!c) {
        return -EINVAL;
    }
    uint32_t key = arch_irq_lock();
    sched_wait_wake_all(&c->head, &c->tail);
    arch_irq_unlock(key);
    return EOK;
}
#endif /* ENABLE_CONDVAR */

#endif /* ENABLE_SYNC */
