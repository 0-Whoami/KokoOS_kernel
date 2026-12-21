/**
 * @file kernel/include/kernel/sched.h
 * @brief Scheduler lifecycle, boot/board hooks, and wait-queue primitives.
 */

#ifndef KERNEL_SCHED_H
#define KERNEL_SCHED_H

#include <kernel/config.h>
#include <kernel/status.h>
#include <kernel/task.h>
#include <kernel/time.h>
#include <kernel/waitq.h>

/** @brief Sentinel `sched_ctx.pending` value requesting Thread-mode MSP idle on ARMv7E-M. */
#define SCHED_IDLE_TOKEN ((task_t *)1u)

/** @brief Consolidated active/pending task pointers (`current` + ARM PendSV `pending`). */
typedef struct sched_ctx {
    task_t *current; /**< Currently executing task TCB (`NULL` when idle on ARM or before sched_start()). */
    task_t *pending; /**< Task TCB or `SCHED_IDLE_TOKEN` queued for deferred ARM PendSV (`NULL` if none). */
} sched_ctx_t;

/** @brief Active scheduler execution context. */
extern sched_ctx_t sched_ctx;

#if ENABLE_HOOKS
/** @brief Idle hook callback type invoked outside kernel IRQ lock around idle sleep. */
typedef void (*sched_idle_hook_t)(void);
void sched_set_idle_hooks(sched_idle_hook_t on_enter, sched_idle_hook_t on_exit);
#endif

#if ENABLE_STACK_GUARD
/** @brief Stack-overflow fault callback type invoked with interrupts masked. */
typedef void (*sched_overflow_hook_t)(task_t *task);
void sched_set_overflow_handler(sched_overflow_hook_t handler);
#endif

void sched_init(void);
void sched_start(void);

static inline task_t *sched_current(void)
{
    return sched_ctx.current;
}

task_t *sched_task(uint8_t id);

void sched_wait_enqueue(waitq_t *wq, uint32_t irq_key) KERNEL_NONNULL(1);
#if ENABLE_TIMERS
int  sched_wait_enqueue_until_now(waitq_t *wq, tick_t now,
                                  tick_t abs_deadline, uint32_t irq_key) KERNEL_NONNULL(1);
int  sched_wait_enqueue_until(waitq_t *wq, tick_t abs_deadline, uint32_t irq_key) KERNEL_NONNULL(1);
void sched_timer_isr(void);
#endif
int  sched_wait_wake_one_nosched(waitq_t *wq) KERNEL_NONNULL(1);
int  sched_wait_wake_one(waitq_t *wq) KERNEL_NONNULL(1);
int  sched_wait_wake_all(waitq_t *wq) KERNEL_NONNULL(1);

#if !UNIQUE_PRIORITIES
void      sched_set_priority(task_t *task, uint8_t priority) KERNEL_NONNULL(1);
#endif
uint32_t *sched_prepare_next_task(uint32_t *current_sp);

#endif /* KERNEL_SCHED_H */
