/**
 * @file kernel/src/sched_priv.h
 * @brief Private scheduler declarations shared across `kernel/src/` modules.
 */

#ifndef SCHED_PRIV_H
#define SCHED_PRIV_H

#include <kernel/debug.h>
#include <kernel/sched.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Task flag bit indicating resources and slot are reclaimed immediately on exit. */
#define TASK_FLAG_DETACHED 0x01u
/** @brief Task flag bit indicating the TCB and stack are caller-supplied static storage. */
#define TASK_FLAG_STATIC   0x02u
/** @brief Task flag bit indicating the task is also queued in the deadline list for a timed wait. */
#define TASK_FLAG_TIMED    0x04u
/** @brief Task flag bit indicating a timed wait expired with `-ETIMEDOUT`. */
#define TASK_FLAG_TIMEDOUT 0x08u

/** @brief Lowest scheduler priority level (upper bound for user priorities). */
#define IDLE_PRIORITY ((uint8_t)(MAX_PRIORITIES - 1))

extern task_t   __start_tcbs[];
extern task_t   __stop_tcbs[];
extern uint32_t sched_ready_mask;
#if ENABLE_SYNC
/** @brief Cached current task slot ID (`0` when idle or before sched_start()). */
extern uint8_t  sched_cur_id;
#endif
extern uint8_t  sched_ready_tail[MAX_PRIORITIES - 1];

#if ENABLE_SYNC && !(HAS_MPU || ENABLE_STACK_GUARD)
void sched_set_cur_id_from_tcb(const task_t *t);
#endif

/**
 * @brief Returns the number of TCB slots in the linker-defined task table.
 */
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
void    sched_ready_enqueue_front(task_t *t);
void    sched_ready_dequeue(task_t *t);
void    sched_task_setup(task_t *tcb,
                         void *stack_addr, size_t stack_bytes,
                         uint8_t priority, uint8_t flags,
                         void *(*entry)(void *), void *arg);
void    sched_task_init_and_schedule(task_t *tcb,
                                     void *stack_addr, size_t stack_bytes,
                                     uint8_t priority, uint8_t flags,
                                     void *(*entry)(void *), void *arg,
                                     task_id_t *out_id);
void    sched_reschedule_locked(void);

void sched_port_reset_state(void);
void sched_port_prepare_idle(void *(*idle_entry)(void *));
void sched_port_task_created(void);
void sched_port_task_exited(void);
int  sched_port_has_user_tasks(void);
void sched_port_idle_wait(void);
KERNEL_NORETURN void sched_port_park_after_exit(void);
KERNEL_NORETURN void sched_port_stack_fault(void);

#if ENABLE_TIMERS
void    sched_deadline_sync_locked(tick_t now);
void    sched_rearm_deadline_locked(tick_t now);
#endif
#if ENABLE_TIMERS
void    sched_rotate_rr_locked(void);
#endif

static inline void sched_sync_cur_id(const task_t *cur);
#include <sched_port.h>

/**
 * @brief Updates the cached current task ID when task identity caching is enabled.
 */
static inline void sched_sync_cur_id(const task_t *cur)
{
#if ENABLE_SYNC
    sched_cur_id = cur ? sched_tcb_id(cur) : 0u;
#else
    (void)cur;
#endif
}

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

int     sched_has_ready_or_pending_irq(void);
#if ENABLE_TIMERS
void    sched_idle_sync_locked(void);
#endif

#if ENABLE_DYN_TASK
void sched_dyn_reset(void);
void sched_dyn_free(task_t *t);
#endif

#if ENABLE_TASK_JOIN
void sched_join_on_exit(task_t *self, void *exit_value);
#endif

#if ENABLE_TASK_ERRNO
extern int sched_boot_errno;
#endif

#ifdef __cplusplus
}
#endif

#endif /* SCHED_PRIV_H */
