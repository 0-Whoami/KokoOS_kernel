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
    mutex_field_set(m, MUTEX_LOCKED_OFFSET, 1u);
    mutex_field_set(m, MUTEX_OWNER_OFFSET, self ? self->id : TASK_NONE);
#if MUTEX_PRIORITY_INHERIT
    if (self) {
        mutex_next_held_set(m, self->held_mutexes);
        self->held_mutexes = m;
    } else {
        mutex_next_held_set(m, NULL);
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
        mutex_t *next = mutex_next_held(held);
        if (held == m) {
            if (previous) {
                mutex_next_held_set(previous, next);
            } else {
                self->held_mutexes = next;
            }
            mutex_next_held_set(m, NULL);
            break;
        }
        previous = held;
        held = next;
    }

    uint8_t best_prio = self->base_priority;
    /* Effective priority equals base_priority only when no PI boost is active. */
    if (self->priority == best_prio) {
        return;
    }
    for (mutex_t *held = self->held_mutexes; held != NULL; held = mutex_next_held(held)) {
        for (uint8_t wid = mutex_field(held, MUTEX_HEAD_OFFSET); wid != TASK_NONE;) {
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
    if (!mutex_field(m, MUTEX_LOCKED_OFFSET) || mutex_field(m, MUTEX_OWNER_OFFSET) != self_id) {
        return K_EPERM;
    }

#if MUTEX_PRIORITY_INHERIT
    mutex_restore_priority_locked(m, self);
#endif

    mutex_field_set(m, MUTEX_LOCKED_OFFSET, 0u);
    mutex_field_set(m, MUTEX_OWNER_OFFSET, TASK_NONE);
    if (mutex_field(m, MUTEX_HEAD_OFFSET) != TASK_NONE) {
        if (allow_resched) {
            sched_wait_wake_one((uint8_t *)(void *)(m->storage + MUTEX_HEAD_OFFSET),
                                (uint8_t *)(void *)(m->storage + MUTEX_TAIL_OFFSET));
        } else {
            sched_wait_wake_one_nosched((uint8_t *)(void *)(m->storage + MUTEX_HEAD_OFFSET),
                                        (uint8_t *)(void *)(m->storage + MUTEX_TAIL_OFFSET));
        }
    }
    return K_OK;
}

/** @brief Initializes every mutex field while the scheduler interrupt lock is held. */
static void mutex_initialize_locked(mutex_t *m)
{
#if MUTEX_PRIORITY_INHERIT
    mutex_next_held_set(m, NULL);
#endif
    mutex_field_set(m, MUTEX_OWNER_OFFSET, TASK_NONE);
    mutex_field_set(m, MUTEX_HEAD_OFFSET, TASK_NONE);
    mutex_field_set(m, MUTEX_TAIL_OFFSET, TASK_NONE);
    mutex_field_set(m, MUTEX_LOCKED_OFFSET, 0u);
    mutex_field_set(m, MUTEX_TYPE_OFFSET, MUTEX_NORMAL);
    mutex_field_set(m, MUTEX_READY_OFFSET, 1u);
}

int mutex_init(mutex_t *m)
{
    if (!m) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    mutex_initialize_locked(m);
    arch_irq_unlock(key);
    return K_OK;
}

int mutex_destroy(mutex_t *m)
{
    if (!m) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    if (!mutex_is_initialized(m)) {
        mutex_initialize_locked(m);
    }
    int rc = mutex_field(m, MUTEX_LOCKED_OFFSET) ? K_EBUSY : K_OK;
    arch_irq_unlock(key);
    return rc;
}

int mutex_lock(mutex_t *m)
{
    if (!m) {
        return K_EINVAL;
    }

    uint32_t key  = arch_irq_lock();
    if (!mutex_is_initialized(m)) {
        mutex_initialize_locked(m);
    }
    task_t  *self = sched_current();
    while (mutex_field(m, MUTEX_LOCKED_OFFSET)) {
#if MUTEX_PRIORITY_INHERIT
        task_t *owner = sched_task(mutex_field(m, MUTEX_OWNER_OFFSET));
        if (owner && self && self->priority < owner->priority) {
            sched_set_priority(owner, self->priority);
        }
#endif
        sched_wait_enqueue((uint8_t *)(void *)(m->storage + MUTEX_HEAD_OFFSET),
                           (uint8_t *)(void *)(m->storage + MUTEX_TAIL_OFFSET), key);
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
    if (!mutex_is_initialized(m)) {
        mutex_initialize_locked(m);
    }
    if (mutex_field(m, MUTEX_LOCKED_OFFSET)) {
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
    if (!mutex_is_initialized(m)) {
        mutex_initialize_locked(m);
    }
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
    cond_field_set(c, COND_HEAD_OFFSET, TASK_NONE);
    cond_field_set(c, COND_TAIL_OFFSET, TASK_NONE);
    cond_field_set(c, COND_READY_OFFSET, 1u);
    return K_OK;
}

int cond_destroy(cond_t *c)
{
    if (!c) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    if (cond_field(c, COND_READY_OFFSET) != 1u) {
        cond_init(c);
    }
    int rc = cond_field(c, COND_HEAD_OFFSET) != TASK_NONE ? K_EBUSY : K_OK;
    arch_irq_unlock(key);
    return rc;
}

int cond_wait(cond_t *c, mutex_t *m)
{
    if (!c || !m) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    if (cond_field(c, COND_READY_OFFSET) != 1u) {
        cond_field_set(c, COND_HEAD_OFFSET, TASK_NONE);
        cond_field_set(c, COND_TAIL_OFFSET, TASK_NONE);
        cond_field_set(c, COND_READY_OFFSET, 1u);
    }
    if (!mutex_is_initialized(m)) {
        mutex_initialize_locked(m);
    }
    int      rc  = mutex_release_locked(m, sched_current(), 0);
    if (rc != K_OK) {
        arch_irq_unlock(key);
        return rc;
    }
    sched_wait_enqueue((uint8_t *)(void *)(c->storage + COND_HEAD_OFFSET),
                       (uint8_t *)(void *)(c->storage + COND_TAIL_OFFSET), key);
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
    if (cond_field(c, COND_READY_OFFSET) != 1u) {
        cond_field_set(c, COND_HEAD_OFFSET, TASK_NONE);
        cond_field_set(c, COND_TAIL_OFFSET, TASK_NONE);
        cond_field_set(c, COND_READY_OFFSET, 1u);
    }
    if (!mutex_is_initialized(m)) {
        mutex_initialize_locked(m);
    }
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

    int wrc = sched_wait_enqueue_until((uint8_t *)(void *)(c->storage + COND_HEAD_OFFSET),
                                       (uint8_t *)(void *)(c->storage + COND_TAIL_OFFSET),
                                       now + ticks, key);
    (void)mutex_lock(m);
    return wrc;
}

int cond_signal(cond_t *c)
{
    if (!c) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    if (cond_field(c, COND_READY_OFFSET) != 1u) {
        cond_field_set(c, COND_HEAD_OFFSET, TASK_NONE);
        cond_field_set(c, COND_TAIL_OFFSET, TASK_NONE);
        cond_field_set(c, COND_READY_OFFSET, 1u);
    }
    sched_wait_wake_one((uint8_t *)(void *)(c->storage + COND_HEAD_OFFSET),
                        (uint8_t *)(void *)(c->storage + COND_TAIL_OFFSET));
    arch_irq_unlock(key);
    return K_OK;
}

int cond_broadcast(cond_t *c)
{
    if (!c) {
        return K_EINVAL;
    }
    uint32_t key = arch_irq_lock();
    if (cond_field(c, COND_READY_OFFSET) != 1u) {
        cond_field_set(c, COND_HEAD_OFFSET, TASK_NONE);
        cond_field_set(c, COND_TAIL_OFFSET, TASK_NONE);
        cond_field_set(c, COND_READY_OFFSET, 1u);
    }
    sched_wait_wake_all((uint8_t *)(void *)(c->storage + COND_HEAD_OFFSET),
                        (uint8_t *)(void *)(c->storage + COND_TAIL_OFFSET));
    arch_irq_unlock(key);
    return K_OK;
}
#endif /* ENABLE_CONDVAR */

#endif /* ENABLE_SYNC */
