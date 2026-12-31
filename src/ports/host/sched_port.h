/**
 * @file kernel/src/ports/host/sched_port.h
 * @brief Compile-time scheduler mechanics for the host port.
 */

#ifndef SCHED_PORT_H
#define SCHED_PORT_H

#include <kernel/arch.h>

extern task_t sched_idle_task;

/** @brief Resolves a host TCB slot, including idle slot zero. */
static inline task_t *sched_tcb(uint8_t id)
{
    return &__start_tcbs[id];
}

/** @brief Returns the TCB slot index, with idle represented by zero. */
static inline uint8_t sched_tcb_id(const task_t *task)
{
    return (uint8_t)(task - __start_tcbs);
}

/** @brief Compares task priorities, treating the host idle fiber as lowest. */
static inline int sched_task_higher_prio(const task_t *a, const task_t *b)
{
    return a->priority < b->priority;
}

/** @brief Returns the host idle fiber TCB. */
static inline task_t *sched_port_idle_task(void)
{
    return &sched_idle_task;
}

/** @brief Returns non-zero when @p task is the host idle fiber. */
static inline int sched_port_is_idle_task(const task_t *task)
{
    return task == &sched_idle_task;
}

/** @brief Host fibers do not use the embedded idle-token representation. */
static inline int sched_port_is_idle_token(const task_t *task)
{
    (void)task;
    return 0;
}

/** @brief Returns the host idle fiber as the scheduler's idle target. */
static inline task_t *sched_port_idle_target(void)
{
    return &sched_idle_task;
}

/** @brief Host context switches always run the currently selected task. */
static inline task_t *sched_port_running_task(task_t *previous)
{
    return previous;
}

/** @brief Reports a pending context switch, if any. */
static inline int sched_port_has_pending_switch(void)
{
    return sched_ctx.pending != NULL;
}

/** @brief Resolves a user-visible host task ID (slot zero is idle). */
static inline int sched_port_has_task_slot(task_id_t id)
{
    return (size_t)id < sched_tcb_count();
}

/** @brief Validates IDs accepted by join and detach APIs. */
static inline int sched_port_has_joinable_id(task_id_t id)
{
    return id != 0u && (size_t)id < sched_tcb_count();
}

/** @brief Checks whether @p tcb names a host user-task slot, not the idle slot. */
static inline int sched_port_tcb_is_user(const task_t *tcb)
{
    return (uintptr_t)tcb > (uintptr_t)__start_tcbs &&
           (uintptr_t)tcb < (uintptr_t)__stop_tcbs;
}

/** @brief Host does not use deferred direct handoff. */
static inline int sched_port_direct_handoff_enabled(void)
{
    return 0;
}

/** @brief Host stack canaries are checked before switching out the current fiber. */
static inline int sched_port_check_stack_before_switch(void)
{
    return 1;
}

/** @brief Switches directly between host fibers. */
static inline void sched_port_switch_context(task_t *previous, task_t *next)
{
    sched_ctx.current = next;
    sched_sync_cur_id(next);
    arch_switch_context(&previous->stack_ptr, next->stack_ptr);
}

/** @brief Host has no deferred idle-token switch. */
static inline void sched_port_switch_to_idle(void)
{
}

/** @brief Clears any deferred-switch state. */
static inline void sched_port_clear_pending(void)
{
    sched_ctx.pending = NULL;
}

/** @brief Host scheduling does not start a task from an unset current context. */
static inline void sched_port_start_without_current(task_t *next)
{
    (void)next;
}

/** @brief Host fibers start only through sched_start(). */
static inline int sched_port_can_start_without_current(void)
{
    return 0;
}

/** @brief Requeues a displaced host task at the tail of its ready queue. */
static inline void sched_port_enqueue_displaced(task_t *task, task_t *previous)
{
    (void)previous;
    sched_ready_enqueue(task);
}

#endif /* SCHED_PORT_H */
