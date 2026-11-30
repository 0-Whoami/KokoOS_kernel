#ifndef SCHED_H
#define SCHED_H

#include "config_defaults.h"
#include <stddef.h>
#include <stdint.h>

typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_BLOCKED,
    TASK_SLEEPING,
    TASK_DEAD,
} task_state_t;

typedef struct task {
    uint32_t     *stack_ptr;
    void         *stack_base;
    size_t        stack_bytes;
    void       *(*entry)(void *);
    void         *arg;
    void         *exit_value;
    uint32_t      wake_tick;
    uint16_t      id;
    uint8_t       priority;
#if MUTEX_PRIORITY_INHERIT
    uint8_t       base_priority;
#endif
    uint8_t       state;
    uint8_t       detached;
    int           task_errno;
    struct task  *next;
    struct task  *prev;
    struct task  *joiner;
} task_t;

/** Initializes scheduler pools and creates the idle task. */
void sched_init(void);

/** Starts scheduling tasks (returns on host once all user tasks exit). */
void sched_start(void);

/** Creates a task; returns 0 on success or positive errno on failure. */
int sched_task_create(uint16_t *out_id, void *stack_addr, size_t stack_bytes,
                      uint8_t priority, uint8_t detached,
                      void *(*entry)(void *), void *arg);

/** Terminates the calling task and stores exit_value for joiners. */
_Noreturn void sched_task_exit(void *exit_value);

/** Waits for task id to exit and optionally stores its exit_value. */
int sched_task_join(uint16_t id, void **out_value);

/** Detaches task id so its slot is reclaimed immediately on exit. */
int sched_task_detach(uint16_t id);

/** Yields the processor to the highest-priority ready task. */
void sched_yield(void);

/** Sleeps the calling task for at least ticks OS ticks. */
void sched_sleep_ticks(uint32_t ticks);

/** Returns the calling task pointer, or NULL before sched_start(). */
task_t *sched_current(void);

/** Blocks the current task on a wait queue; caller must hold arch_irq_lock(). */
void sched_wait_enqueue(task_t **head, task_t **tail, uint32_t irq_key);

/** Wakes the highest-priority/first task on a wait queue; returns 1 if woken. */
int sched_wait_wake_one(task_t **head, task_t **tail);

/** Wakes all tasks waiting on a wait queue; returns count woken. */
int sched_wait_wake_all(task_t **head, task_t **tail);

/** Boosts or restores task priority for mutex priority inheritance. */
void sched_set_priority(task_t *task, uint8_t priority);

/** Advances system tick from SysTick ISR on interrupt-driven architectures. */
void sched_tick_isr(void);

#endif /* SCHED_H */
