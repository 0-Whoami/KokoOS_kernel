/**
 * @file kernel/src/sched_priv.h
 * @brief Private scheduler declarations shared across `kernel/src/` modules.
 */

#ifndef SCHED_PRIV_H
#define SCHED_PRIV_H

#include <kernel/debug.h>
#include <kernel/sched.h>

/** @brief Task flag bit indicating resources and slot are reclaimed immediately on exit. */
#define TASK_FLAG_DETACHED 0x01u
/** @brief Task flag bit indicating the TCB and stack are caller-supplied static storage. */
#define TASK_FLAG_STATIC   0x02u
/** @brief Task flag bit indicating the task is also queued in the deadline list for a timed wait. */
#define TASK_FLAG_TIMED    0x04u
/** @brief Task flag bit indicating a timed wait expired with `-ETIMEDOUT`. */
#define TASK_FLAG_TIMEDOUT 0x08u

/** @brief Lowest scheduler priority level (idle sentinel on host; upper bound for user priorities). */
#define IDLE_PRIORITY ((uint8_t)(MAX_PRIORITIES - 1))

extern task_t   __start_tcbs[];
extern task_t   __stop_tcbs[];
#if TARGET_HOST
extern task_t   sched_idle_task;
#endif
extern uint32_t sched_ready_mask;
#if ENABLE_SYNC
/** @brief Cached current task slot ID (`0` when idle or before sched_start()). */
extern uint8_t  sched_cur_id;
#endif
#if !UNIQUE_PRIORITIES
extern uint8_t  sched_ready_tail[MAX_PRIORITIES - 1];
#endif

#if !TARGET_HOST && ENABLE_SYNC && !(HAS_MPU || ENABLE_STACK_GUARD)
void    sched_set_cur_id_from_tcb(const task_t *t);
#endif

/**
 * @brief Resolves a non-zero task slot ID to its `task_t *` pointer.
 *
 * On `TARGET_HOST`, slot `0` is `sched_idle_task` (`&__start_tcbs[id]`).
 * On `TARGET_ARMV7EM`, `__start_tcbs[0]` is user task `1` (`&__start_tcbs[id - 1u]`).
 */
static inline task_t *sched_tcb(uint8_t id)
{
#if TARGET_HOST
    return &__start_tcbs[id];
#else
    return &__start_tcbs[id - 1u];
#endif
}

/**
 * @brief Computes a task's 1-based slot ID (or `0` for `sched_idle_task` on host) from pointer offset.
 */
static inline uint8_t sched_tcb_id(const task_t *t)
{
#if TARGET_HOST
    return (uint8_t)(t - __start_tcbs);
#else
    return (uint8_t)((t - __start_tcbs) + 1);
#endif
}

static inline size_t sched_tcb_count(void)
{
    return (size_t)(__stop_tcbs - __start_tcbs);
}

#if UNIQUE_PRIORITIES
/**
 * @brief Returns the zero-based static priority rank (`0` = highest) for `Profile S`.
 */
static inline uint32_t sched_task_rank(const task_t *t)
{
#if TARGET_HOST
    return (uint32_t)(t - __start_tcbs) - 1u;
#else
    return (uint32_t)(t - __start_tcbs);
#endif
}

/**
 * @brief Returns the TCB corresponding to a zero-based static priority rank.
 */
static inline task_t *sched_task_by_rank(uint32_t rank)
{
#if TARGET_HOST
    return &__start_tcbs[rank + 1u];
#else
    return &__start_tcbs[rank];
#endif
}
#endif

/**
 * @brief Returns non-zero if task @p a has strictly higher priority than task @p b.
 */
static inline int sched_task_higher_prio(const task_t *a, const task_t *b)
{
#if UNIQUE_PRIORITIES
#if TARGET_HOST
    if (b == &sched_idle_task) {
        return a != &sched_idle_task;
    }
    if (a == &sched_idle_task) {
        return 0;
    }
#endif
    return sched_task_rank(a) < sched_task_rank(b);
#else
    return a->priority < b->priority;
#endif
}

/**
 * @brief Returns the zero-based index of the least-significant set bit in @p mask.
 *
 * @param[in] mask Non-zero 32-bit bitmask.
 * @return Bit index in `[0, 31]` of the lowest set bit.
 * @pre `mask != 0`.
 */
static inline uint32_t sched_ctz32(uint32_t mask)
{
    return (uint32_t)__builtin_ctz(mask);
}

void    sched_free_slot_only(task_t *t);
void    sched_free_slot_and_tcb(task_t *t);
void    sched_ready_enqueue(task_t *t);
void    sched_ready_dequeue(task_t *t);
void    sched_task_init_and_schedule(task_t *tcb,
                                     void *stack_addr, size_t stack_bytes,
                                     uint8_t priority, uint8_t flags,
                                     void *(*entry)(void *), void *arg,
                                     task_id_t *out_id);
void    sched_reschedule_locked(void);

/**
 * @brief Reschedules the current task, unlocks IRQs so deferred PendSV switches out
 *        synchronously, and re-locks IRQs upon resuming the task.
 *
 * @param[in] key Lock key returned by arch_irq_lock().
 * @return Lock key from the post-resume arch_irq_lock() call to pass to arch_irq_unlock().
 * @pre Caller holds arch_irq_lock() at task level (not inside an ISR) with
 *      @p key unmasking PendSV (e.g. `BASEPRI == 0` on ARMv7E-M).
 */
uint32_t sched_block_unlock(uint32_t key);

#if ENABLE_TIMERS
void    sched_deadline_sync_locked(tick_t now);
void    sched_rearm_deadline_locked(tick_t now);
#endif
#if ENABLE_RR && (RR_SLICE_US > 0)
void    sched_rotate_rr_locked(void);
#endif

#if !TARGET_HOST
int     sched_has_ready_or_pending_irq(void);
#if ENABLE_TIMERS
void    sched_idle_sync_locked(void);
#endif
#if ENABLE_HOOKS
void    sched_idle_enter_hook(void);
void    sched_idle_exit_hook(void);
#endif
#endif

#if ENABLE_DYN_TASK
void sched_dyn_reset(void);
void sched_dyn_free(task_t *t);
#endif

#if ENABLE_TASK_JOIN
void sched_join_on_exit(task_t *self, void *exit_value);
#endif

#if ENABLE_STACK_GUARD
void sched_overflow_notify(task_t *task);
#endif

#if ENABLE_TASK_ERRNO
extern int sched_boot_errno;
#endif

#endif /* SCHED_PRIV_H */
