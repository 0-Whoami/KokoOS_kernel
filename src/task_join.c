/**
 * @file kernel/src/task_join.c
 * @brief Optional task join and detach lifecycle management (`ENABLE_TASK_JOIN`).
 */

#include "sched_priv.h"
#include <kernel/arch.h>

#if ENABLE_TASK_JOIN

/**
 * @brief Wakes a blocked task waiting in task_join() on @p task, if present.
 */
static void wake_joiner(task_t *task)
{
    if (task->joiner != TASK_NONE) {
        task_t *joiner = sched_tcb(task->joiner);
        task->joiner   = TASK_NONE;
        if (joiner && joiner->state == TASK_BLOCKED) {
            joiner->state = TASK_READY;
            sched_ready_enqueue(joiner);
        }
    }
}

void sched_join_on_exit(task_t *self, void *exit_value)
{
    if (self->flags & TASK_FLAG_DETACHED) {
        sched_free_slot_and_tcb(self);
    } else {
        self->exit_value = exit_value;
        self->state      = TASK_DEAD;
        wake_joiner(self);
    }
}

int task_join(task_id_t id, void **out_value)
{
#if TARGET_HOST
    if (id == 0u || (size_t)id >= sched_tcb_count()) {
        return -EINVAL;
    }
#else
    if (id == 0u || (size_t)id > sched_tcb_count()) {
        return -EINVAL;
    }
#endif

    uint32_t key    = arch_irq_lock();
    task_t  *target = sched_tcb((uint8_t)id);
    if (!target || target == sched_ctx.current || target->state == TASK_UNUSED ||
        (target->flags & TASK_FLAG_DETACHED)) {
        arch_irq_unlock(key);
        return -EINVAL;
    }

    if (target->state != TASK_DEAD) {
        if (target->joiner != TASK_NONE) {
            arch_irq_unlock(key);
            return -EINVAL;
        }
        target->joiner           = sched_tcb_id(sched_ctx.current);
        sched_ctx.current->state = TASK_BLOCKED;
        key = sched_block_unlock(key);
    }

    if (out_value) {
        *out_value = target->exit_value;
    }
    sched_free_slot_and_tcb(target);
    arch_irq_unlock(key);
    return EOK;
}

int task_detach(task_id_t id)
{
#if TARGET_HOST
    if (id == 0u || (size_t)id >= sched_tcb_count()) {
        return -EINVAL;
    }
#else
    if (id == 0u || (size_t)id > sched_tcb_count()) {
        return -EINVAL;
    }
#endif

    uint32_t key    = arch_irq_lock();
    task_t  *target = sched_tcb((uint8_t)id);
    if (!target || target->state == TASK_UNUSED) {
        arch_irq_unlock(key);
        return -EINVAL;
    }

    if (target->joiner != TASK_NONE) {
        arch_irq_unlock(key);
        return -EBUSY;
    }
    if (target->state == TASK_DEAD) {
        sched_free_slot_and_tcb(target);
    } else {
        target->flags |= TASK_FLAG_DETACHED;
    }
    arch_irq_unlock(key);
    return EOK;
}

#endif /* ENABLE_TASK_JOIN */
