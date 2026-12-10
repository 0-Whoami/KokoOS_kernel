#ifndef SCHED_H
#define SCHED_H

#include "config_defaults.h"
#include <stddef.h>
#include <stdint.h>

#define TASK_NONE 0xFFu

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
    void       *(*entry)(void *);
#if ENABLE_TASK_JOIN
    union {
        void     *arg;
        void     *exit_value;
    };
#else
    void         *arg;
#endif
    uint32_t      wake_tick;
#if ENABLE_TASK_ERRNO
    int           task_errno;
#endif
    uint8_t       id;
    uint8_t       priority;
#if MUTEX_PRIORITY_INHERIT
    uint8_t       base_priority;
#endif
    uint8_t       state;
    uint8_t       flags;
    uint8_t       next;
    uint8_t       prev;
#if ENABLE_TASK_JOIN
    uint8_t       joiner;
#endif
} task_t;

/** Initializes scheduler pools and creates the idle task. */
void sched_init(void);

/** Starts scheduling tasks (returns on host once all user tasks exit). */
void sched_start(void);

/** Creates a dynamic task; returns 0 on success or positive errno on failure. */
int sched_task_create(uint16_t *out_id, void *stack_addr, size_t stack_bytes,
                      uint8_t priority, uint8_t detached,
                      void *(*entry)(void *), void *arg);

/** Creates a task from caller-supplied TCB and stack; returns 0 or positive errno. */
int sched_task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes,
                             uint8_t priority, uint8_t detached,
                             void *(*entry)(void *), void *arg, uint16_t *out_id);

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

/** Returns task pointer for slot id, or NULL if invalid or unused. */
task_t *sched_task(uint8_t id);

/** Blocks the current task on a wait queue; caller must hold arch_irq_lock(). */
void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key);

/** Wakes the first task on a wait queue; returns 1 if woken. */
int sched_wait_wake_one(uint8_t *head, uint8_t *tail);

/** Wakes all tasks waiting on a wait queue; returns count woken. */
int sched_wait_wake_all(uint8_t *head, uint8_t *tail);

/** Boosts or restores task priority for mutex priority inheritance. */
void sched_set_priority(task_t *task, uint8_t priority);

/** Advances system tick from SysTick ISR on interrupt-driven architectures. */
void sched_tick_isr(void);

#endif /* SCHED_H */
