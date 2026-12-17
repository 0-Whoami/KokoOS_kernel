/**
 * @file kernel/modules/stack_guard.c
 * @brief Optional stack-overflow canary fault dispatch (`ENABLE_STACK_GUARD`).
 */

#include "sched_internal.h"
#include <kernel/internal/arch.h>

#if ENABLE_STACK_GUARD

/** @brief Optional registered stack-overflow handler (`NULL` uses target trap/halt). */
static sched_overflow_hook_t overflow_handler;

void sched_set_overflow_handler(sched_overflow_hook_t handler)
{
    uint32_t key     = arch_irq_lock();
    overflow_handler = handler;
    arch_irq_unlock(key);
}

void sched_overflow_notify(task_t *task)
{
    if (overflow_handler) {
        overflow_handler(task);
        return;
    }
#if TARGET_HOST
    __builtin_trap();
#else
    arch_stop_scheduler();
#endif
}

#endif /* ENABLE_STACK_GUARD */
