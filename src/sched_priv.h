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

/** @brief Lowest scheduler priority level, permanently assigned to the idle task. */
#define IDLE_PRIORITY ((uint8_t)(MAX_PRIORITIES - 1))

extern task_t   __start_tcbs[];
extern task_t   __stop_tcbs[];
extern task_t   sched_idle_task;
extern uint32_t sched_ready_mask;
extern uint8_t  sched_ready_head[MAX_PRIORITIES - 1];

static inline task_t *sched_tcb(uint8_t id)
{
    return &__start_tcbs[id];
}

static inline size_t sched_tcb_count(void)
{
    return (size_t)(__stop_tcbs - __start_tcbs);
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
void    sched_task_init_and_schedule(task_t *tcb, uint8_t slot_id,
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
void    sched_deadline_sync_locked(tick_t now);
void    sched_rearm_deadline_locked(tick_t now);
void    sched_rotate_rr_locked(void);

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
