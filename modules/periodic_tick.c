/**
 * @file kernel/modules/periodic_tick.c
 * @brief Opt-in periodic tick mode ISR (`ENABLE_PERIODIC_TICK == 1`).
 */

#include "../src/sched_internal.h"
#include "arch.h"

#if ENABLE_PERIODIC_TICK

void sched_tick_isr(void)
{
    uint32_t key = arch_irq_lock();
    uint64_t now = arch_counter_read();
    sched_deadline_sync_locked(now);

#if SCHED_ROUND_ROBIN
    task_t *cur = sched_current_task;
    if (cur && cur != &sched_idle_task && cur->state == TASK_RUNNING &&
        sched_ready_mask != 0u &&
        arch_count_trailing_zeros32(sched_ready_mask) >= cur->priority &&
        sched_ready_head[cur->priority] != TASK_NONE) {
        sched_rotate_rr_locked();
        arch_irq_unlock(key);
        return;
    }
#endif

    sched_reschedule_locked();
    arch_irq_unlock(key);
}

#endif /* ENABLE_PERIODIC_TICK */
