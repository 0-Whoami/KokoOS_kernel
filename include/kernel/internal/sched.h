/**
 * @file kernel/include/kernel/internal/sched.h
 * @brief Internal scheduler primitives shared across kernel, OS boot, and board ports.
 */

#ifndef KERNEL_INTERNAL_SCHED_H
#define KERNEL_INTERNAL_SCHED_H

#include <kernel/config.h>
#include <kernel/status.h>
#include <kernel/task.h>
#include <kernel/time.h>

/** @brief Currently executing task TCB (`NULL` before sched_start()). */
extern task_t *sched_current_task;
/** @brief Task TCB queued for deferred ARM PendSV context switch (`NULL` if none). */
extern task_t *sched_pending_next_task;

/** @brief Idle hook callback type invoked outside kernel IRQ lock around idle sleep. */
typedef void (*sched_idle_hook_t)(void);

/** @brief Stack-overflow fault callback type invoked with interrupts masked. */
typedef void (*sched_overflow_hook_t)(task_t *task);

void sched_set_idle_hooks(sched_idle_hook_t on_enter, sched_idle_hook_t on_exit);
void sched_set_overflow_handler(sched_overflow_hook_t handler);
void sched_init(void);
void sched_start(void);

static inline task_t *sched_current(void)
{
    return sched_current_task;
}

task_t *sched_task(uint8_t id);

void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key);
int  sched_wait_enqueue_until_now(uint8_t *head, uint8_t *tail, tick_t now,
                                  tick_t abs_deadline, uint32_t irq_key);
int  sched_wait_enqueue_until(uint8_t *head, uint8_t *tail, tick_t abs_deadline, uint32_t irq_key);
int  sched_wait_wake_one_nosched(uint8_t *head, uint8_t *tail);
int  sched_wait_wake_one(uint8_t *head, uint8_t *tail);
int  sched_wait_wake_all(uint8_t *head, uint8_t *tail);

void sched_set_priority(task_t *task, uint8_t priority);
void sched_timer_isr(void);

#endif /* KERNEL_INTERNAL_SCHED_H */
