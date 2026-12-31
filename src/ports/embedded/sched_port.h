/**
 * @file kernel/src/ports/embedded/sched_port.h
 * @brief Compile-time scheduler mechanics for embedded architecture ports.
 */

#ifndef SCHED_PORT_H
#define SCHED_PORT_H

#include <kernel/arch.h>

/** @brief Resolves the 1-based user task ID to its linker-defined TCB slot. */
static inline task_t *sched_tcb(uint8_t id)
{
    return &__start_tcbs[id - 1u];
}

/** @brief Returns the 1-based task ID for a linker-defined TCB slot. */
static inline uint8_t sched_tcb_id(const task_t *task)
{
    return (uint8_t)((task - __start_tcbs) + 1);
}

/** @brief Compares task priorities. */
static inline int sched_task_higher_prio(const task_t *a, const task_t *b)
{
    return a->priority < b->priority;
}

/** @brief Embedded idle runs without a task-control block. */
static inline task_t *sched_port_idle_task(void)
{
    return NULL;
}

/** @brief Embedded idle is represented by a token, not a task. */
static inline int sched_port_is_idle_task(const task_t *task)
{
    (void)task;
    return 0;
}

/** @brief Identifies the embedded idle token. */
static inline int sched_port_is_idle_token(const task_t *task)
{
    return task == SCHED_IDLE_TOKEN;
}

/** @brief Returns the embedded idle token as the scheduler's idle target. */
static inline task_t *sched_port_idle_target(void)
{
    return SCHED_IDLE_TOKEN;
}

/** @brief Returns the pending task when it supersedes the current task. */
static inline task_t *sched_port_running_task(task_t *previous)
{
    task_t *pending = sched_ctx.pending;
    return pending && !sched_port_is_idle_token(pending) ? pending : previous;
}

/** @brief Reports a pending context switch, including a pending idle token. */
static inline int sched_port_has_pending_switch(void)
{
    return sched_ctx.pending != NULL;
}

/** @brief Resolves a valid 1-based task ID. */
static inline int sched_port_has_task_slot(task_id_t id)
{
    return id != TASK_NONE && (size_t)id <= sched_tcb_count();
}

/** @brief Validates IDs accepted by join and detach APIs. */
static inline int sched_port_has_joinable_id(task_id_t id)
{
    return id != TASK_NONE && (size_t)id <= sched_tcb_count();
}

/** @brief Checks whether @p tcb names a registered embedded task slot. */
static inline int sched_port_tcb_is_user(const task_t *tcb)
{
    return (uintptr_t)tcb >= (uintptr_t)__start_tcbs &&
           (uintptr_t)tcb < (uintptr_t)__stop_tcbs;
}

/** @brief Embedded ports can use deferred direct handoff. */
static inline int sched_port_direct_handoff_enabled(void)
{
    return 1;
}

/** @brief Embedded stack guards are checked after the architecture saves SP. */
static inline int sched_port_check_stack_before_switch(void)
{
    return 0;
}

/** @brief Requests a deferred switch to @p next through the architecture port. */
static inline void sched_port_switch_context(task_t *previous, task_t *next)
{
    (void)previous;
    sched_ctx.pending = next;
    arch_yield();
}

/** @brief Requests a deferred switch into the embedded idle loop. */
static inline void sched_port_switch_to_idle(void)
{
    sched_ctx.pending = SCHED_IDLE_TOKEN;
    arch_yield();
}

/** @brief Clears any deferred-switch state. */
static inline void sched_port_clear_pending(void)
{
    sched_ctx.pending = NULL;
}

/** @brief Starts the first embedded task through the deferred architecture path. */
static inline void sched_port_start_without_current(task_t *next)
{
    sched_ctx.pending = next;
    arch_yield();
}

/** @brief Embedded ports can launch the first task through PendSV. */
static inline int sched_port_can_start_without_current(void)
{
    return 1;
}

/** @brief Preserves the displaced PendSV task at the head of its ready queue. */
static inline void sched_port_enqueue_displaced(task_t *task, task_t *previous)
{
    if (task != previous) {
        sched_ready_enqueue_front(task);
    } else {
        sched_ready_enqueue(task);
    }
}

#endif /* SCHED_PORT_H */
