/**
 * @file kernel/src/sync.c
 * @brief Native kernel mutexes (with optional lazy 1-hop priority inheritance) and condition variables.
 */

#include "sched_priv.h"
#include <kernel/arch.h>
#include <kernel/sync.h>

#if ENABLE_SYNC

_Static_assert(TASK_NONE == 0u, "Zero-initialized sync structs require TASK_NONE == 0");

/**
 * @brief Records ownership of @p m on @p self without touching `held_mutexes` (lazy PI).
 */
static void mutex_acquire_locked(mutex_t *m, task_t *self)
{
    m->owner = self ? sched_tcb_id(self) : TASK_NONE;
}

#if ENABLE_PI
/**
 * @brief Unlinks @p m from @p self's `held_mutexes` list and recomputes 1-hop effective priority.
 *
 * Called lazily only when `m->pi_linked != 0`. Scans all remaining linked held mutexes
 * and their circular waiter queues so nested out-of-order mutex unlocks retain the highest
 * waiter priority across remaining held mutexes rather than dropping prematurely to `base_priority`.
 */
static void mutex_restore_priority_locked(mutex_t *m, task_t *self)
{
    m->pi_linked = 0u;
    if (!self) {
        m->next_held = NULL;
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
        uint8_t tail_id = held->wq.tail;
        if (tail_id == TASK_NONE) {
            continue;
        }
        uint8_t wid = sched_tcb(tail_id)->next;
        for (;;) {
            task_t *w = sched_tcb(wid);
            if (w->priority < best_prio) {
                best_prio = w->priority;
            }
            if (wid == tail_id) {
                break;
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
 * @brief Releases @p m, updates inherited priority if lazily linked, and wakes one waiter.
 */
static int mutex_release_locked(mutex_t *m, task_t *self, int allow_resched)
{
    uint8_t self_id = self ? sched_tcb_id(self) : TASK_NONE;
    if (m->owner == TASK_NONE || m->owner != self_id) {
        return -EPERM;
    }

#if ENABLE_PI
    if (m->pi_linked) {
        mutex_restore_priority_locked(m, self);
    }
#endif

    m->owner = TASK_NONE;
    if (m->wq.tail != TASK_NONE) {
        if (allow_resched) {
            sched_wait_wake_one(&m->wq);
        } else {
            sched_wait_wake_one_nosched(&m->wq);
        }
    }
    return EOK;
}

int mutex_init(mutex_t *m)
{
#if ENABLE_RUNTIME_CHECKS
    if (!m) {
        return -EINVAL;
    }
#endif
    *m = (mutex_t){ 0 };
    return EOK;
}

int mutex_destroy(mutex_t *m)
{
#if ENABLE_RUNTIME_CHECKS
    if (!m) {
        return -EINVAL;
    }
#endif
    uint32_t key = arch_irq_lock();
    int      rc  = (m->owner != TASK_NONE) ? -EBUSY : EOK;
    arch_irq_unlock(key);
    return rc;
}

__attribute__((noinline)) int mutex_lock_slow(mutex_t *m)
{
#if ENABLE_RUNTIME_CHECKS
    if (!m) {
        return -EINVAL;
    }
#endif

    uint32_t key  = arch_irq_lock();
    task_t  *self = sched_current();
    while (m->owner != TASK_NONE) {
#if ENABLE_PI
        task_t *owner = sched_tcb(m->owner);
        if (owner && self && owner != self && self->priority < owner->base_priority) {
            if (!m->pi_linked) {
                m->pi_linked        = 1u;
                m->next_held        = owner->held_mutexes;
                owner->held_mutexes = m;
            }
            if (self->priority < owner->priority) {
                sched_set_priority(owner, self->priority);
            }
        }
#endif
        sched_wait_enqueue(&m->wq, key);
        key = arch_irq_lock();
    }

    mutex_acquire_locked(m, self);
    arch_irq_unlock(key);
    return EOK;
}

int (mutex_lock)(mutex_t *m)
{
    return mutex_lock_slow(m);
}

int mutex_trylock(mutex_t *m)
{
#if ENABLE_RUNTIME_CHECKS
    if (!m) {
        return -EINVAL;
    }
#endif
    uint32_t key = arch_irq_lock();
    if (m->owner != TASK_NONE) {
        arch_irq_unlock(key);
        return -EBUSY;
    }
    mutex_acquire_locked(m, sched_current());
    arch_irq_unlock(key);
    return EOK;
}

__attribute__((noinline)) int mutex_unlock_slow(mutex_t *m)
{
#if ENABLE_RUNTIME_CHECKS
    if (!m) {
        return -EINVAL;
    }
#endif
    uint32_t key = arch_irq_lock();
    int      rc  = mutex_release_locked(m, sched_current(), 1);
    arch_irq_unlock(key);
    return rc;
}

int (mutex_unlock)(mutex_t *m)
{
    return mutex_unlock_slow(m);
}

#if ENABLE_CONDVAR
int cond_init(cond_t *c)
{
#if ENABLE_RUNTIME_CHECKS
    if (!c) {
        return -EINVAL;
    }
#endif
    waitq_init(&c->wq);
    return EOK;
}

int cond_destroy(cond_t *c)
{
#if ENABLE_RUNTIME_CHECKS
    if (!c) {
        return -EINVAL;
    }
#endif
    uint32_t key = arch_irq_lock();
    int      rc  = (c->wq.tail != TASK_NONE) ? -EBUSY : EOK;
    arch_irq_unlock(key);
    return rc;
}

int cond_wait(cond_t *c, mutex_t *m)
{
#if ENABLE_RUNTIME_CHECKS
    if (!c || !m) {
        return -EINVAL;
    }
#endif
    uint32_t key = arch_irq_lock();
    int      rc  = mutex_release_locked(m, sched_current(), 0);
    if (rc != EOK) {
        arch_irq_unlock(key);
        return rc;
    }
    sched_wait_enqueue(&c->wq, key);
    return mutex_lock(m);
}

#if ENABLE_TIMERS
int cond_wait_timeout_us(cond_t *c, mutex_t *m, uint64_t timeout_us)
{
#if ENABLE_RUNTIME_CHECKS
    if (!c || !m) {
        return -EINVAL;
    }
#endif
    tick_t ticks = (tick_t)0;
    int    trc   = time_us_to_ticks(timeout_us, &ticks);
    if (trc != EOK) {
        return trc;
    }

    uint32_t key = arch_irq_lock();
    tick_t   now = arch_counter_read();
    int      rc  = mutex_release_locked(m, sched_current(), 0);
    if (rc != EOK) {
        arch_irq_unlock(key);
        return rc;
    }

    int wrc = sched_wait_enqueue_until_now(&c->wq, now,
                                           (tick_t)(now + ticks), key);
    (void)mutex_lock(m);
    return wrc;
}
#endif /* ENABLE_TIMERS */

int cond_signal(cond_t *c)
{
#if ENABLE_RUNTIME_CHECKS
    if (!c) {
        return -EINVAL;
    }
#endif
    uint32_t key = arch_irq_lock();
    sched_wait_wake_one(&c->wq);
    arch_irq_unlock(key);
    return EOK;
}

int cond_broadcast(cond_t *c)
{
#if ENABLE_RUNTIME_CHECKS
    if (!c) {
        return -EINVAL;
    }
#endif
    uint32_t key = arch_irq_lock();
    sched_wait_wake_all(&c->wq);
    arch_irq_unlock(key);
    return EOK;
}
#endif /* ENABLE_CONDVAR */

#endif /* ENABLE_SYNC */
