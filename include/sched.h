/**
 * @file kernel/include/sched.h
 * @brief Priority-preemptive task scheduler, wait queues, and TCB definitions.
 */

#ifndef SCHED_H
#define SCHED_H

#include "config_defaults.h"
#include <stddef.h>
#include <stdint.h>

/** @brief Sentinel task slot index indicating an empty queue link, no joiner, or no task (`MAX_TASKS <= 254`). */
#define TASK_NONE 0xFFu

#if HAS_MPU
/** @brief Required stack buffer alignment in bytes (`32u` for ARMv7E-M MPU, `16u` otherwise). */
#define TASK_STACK_ALIGN 32u
#else
/** @brief Required stack buffer alignment in bytes (`32u` for ARMv7E-M MPU, `16u` otherwise). */
#define TASK_STACK_ALIGN 16u
#endif

/**
 * @brief Lifecycle states of a kernel task control block (`task_t`).
 */
typedef enum {
    TASK_UNUSED = 0, /**< Slot is free/unallocated or already reclaimed. */
    TASK_READY,      /**< Runnable and linked into a priority ready queue. */
    TASK_RUNNING,    /**< Currently executing on the CPU (`sched_current()`). */
    TASK_BLOCKED,    /**< Waiting on a mutex, condition variable, or sched_task_join(). */
    TASK_SLEEPING,   /**< Waiting on the sorted sleep list until `wake_tick`. */
    TASK_DEAD,       /**< Exited via sched_task_exit(); awaiting sched_task_join() (`ENABLE_TASK_JOIN != 0`). */
} task_state_t;

/**
 * @brief Kernel Task Control Block (TCB) representing one scheduled task.
 */
typedef struct task {
    uint32_t     *stack_ptr;     /**< Saved stack pointer (or host `ucontext_t *` cast to `uint32_t *`). */
#if ENABLE_STACK_GUARD || HAS_MPU
    void         *stack_base;    /**< Lowest address of the task stack buffer (for guard/MPU checks). */
#endif
#if ENABLE_TASK_JOIN
    union {
        void     *exit_value;    /**< Exit value stored when `TASK_DEAD` for sched_task_join(). */
        uint32_t  wake_tick;     /**< Target OS tick when a `TASK_SLEEPING` task wakes. */
    };
#else
    uint32_t      wake_tick;     /**< Target OS tick when a `TASK_SLEEPING` task wakes. */
#endif
#if ENABLE_TASK_ERRNO
    int           task_errno;    /**< Per-task `errno` storage returned by errno_location(). */
#endif
    uint8_t       id;            /**< Task slot index in `task_slots[]` (`0` = idle, `1..MAX_TASKS-1` = user). */
    uint8_t       priority;      /**< Current effective priority (`0` = highest, `MAX_PRIORITIES - 1` = idle). */
#if MUTEX_PRIORITY_INHERIT
    uint8_t       base_priority; /**< Base priority restored when releasing an inherited-priority mutex. */
#endif
    uint8_t       state;         /**< Current task lifecycle state (`task_state_t`). */
    uint8_t       flags;         /**< Internal flags (`0x01` = detached, `0x02` = static TCB/stack). */
    uint8_t       next;          /**< Next task slot index in ready, sleep, or wait queue (`TASK_NONE` if none). */
    uint8_t       prev;          /**< Previous task slot index in ready, sleep, or wait queue (`TASK_NONE` if none). */
#if ENABLE_TASK_JOIN
    uint8_t       joiner;        /**< Slot index of task blocked in sched_task_join() (`TASK_NONE` if none). */
#endif
} task_t;

/**
 * @brief Declares a stack buffer `name` of `bytes` bytes aligned to `TASK_STACK_ALIGN`.
 *
 * @param name  Identifier of the `uint8_t` array stack buffer.
 * @param bytes Stack buffer size in bytes.
 */
#define TASK_STACK_DEFINE(name, bytes) \
    uint8_t name[(bytes)] __attribute__((aligned(TASK_STACK_ALIGN)))

/**
 * @brief Defines static TCB (`<name>_tcb`) and `TASK_STACK_ALIGN`-aligned stack (`<name>_stack`).
 *
 * Enforces `stack_bytes >= 512u` at compile time for use with sched_task_create_static().
 *
 * @param name        Identifier prefix generating `<name>_tcb` and `<name>_stack`.
 * @param stack_bytes Stack buffer size in bytes (`>= 512u`).
 */
#define TASK_DEFINE(name, stack_bytes)                                        \
    _Static_assert((stack_bytes) >= 512u, "Task stack must be >= 512 bytes"); \
    static task_t name##_tcb;                                                 \
    static TASK_STACK_DEFINE(name##_stack, (stack_bytes))

/** @brief Currently executing task TCB (`NULL` before sched_start()`). Protected by arch_irq_lock() or PendSV. */
extern task_t *sched_current_task;
/** @brief Task TCB queued for deferred ARM PendSV context switch (`NULL` if none). Protected by arch_irq_lock(). */
extern task_t *sched_pending_next_task;
/** @brief Monotonic OS tick counter (in ticks at `TICK_HZ`, modulo 2^32). Protected by arch_irq_lock() / tick ISR. */
extern volatile uint32_t sched_tick_count;

#if ENABLE_STACK_GUARD
/**
 * @brief Hook invoked when a task fails arch_stack_guard_check() during scheduling.
 *
 * The kernel provides a weak default that traps on host (`__builtin_trap()`) or halts
 * via arch_stop_scheduler() on embedded targets. Applications or tests may provide a
 * strong override.
 *
 * @param[in] task Task TCB whose stack guard check failed.
 * @note Invoked with interrupts masked (`arch_irq_lock()` or `PendSV_Handler`).
 */
void sched_on_stack_overflow(task_t *task);
#endif

/**
 * @brief Initializes scheduler queues, task slot pools, and the idle task.
 *
 * Calls arch_init(), resets ready/sleep lists and `task_slots[]`, marks dynamic
 * TCBs `TASK_UNUSED`, and populates slot `0` with the idle task at priority
 * `MAX_PRIORITIES - 1`.
 *
 * @pre Must be called once at boot before any other `sched_*` or `pthread_*` API.
 */
void sched_init(void);

/**
 * @brief Starts task scheduling by transferring control to the highest-priority ready task.
 *
 * @pre sched_init() has completed.
 * @note Never returns on embedded targets. On `TARGET_HOST`, returns once all user
 *       tasks have exited and the sleep queue is empty.
 */
void sched_start(void);

/**
 * @brief Creates a dynamic task from the kernel's `MAX_DYNAMIC_TASKS` TCB pool.
 *
 * Allocates a TCB from `dyn_tasks[]` and a free slot in `task_slots[]`, initializes
 * the stack, enqueues the task as `TASK_READY`, and preempts if its priority is
 * higher (`<`) than the currently running task.
 *
 * @param[out] out_id      Optional pointer receiving the task ID (`1..MAX_TASKS-1`); may be `NULL`.
 * @param[in]  stack_addr  Optional stack buffer; if `NULL`, uses a pooled `DEFAULT_STACK_SIZE` stack.
 * @param[in]  stack_bytes Size of `stack_addr` in bytes (`>= 512` when `stack_addr != NULL`).
 * @param[in]  priority    Task priority in `[0, MAX_PRIORITIES - 2]` (`0` = highest).
 * @param[in]  detached    Non-zero to auto-reclaim slot on exit; `0` for joinable.
 * @param[in]  entry       Task entry function (must not be `NULL`).
 * @param[in]  arg         Opaque argument passed to `entry`.
 * @retval 0      Task created and made ready.
 * @retval EINVAL `entry` is `NULL`, `priority >= MAX_PRIORITIES - 1`, `stack_addr != NULL && stack_bytes < 512`, or `stack_addr` is not 32-byte aligned when `HAS_MPU != 0`.
 * @retval EAGAIN `MAX_DYNAMIC_TASKS == 0`, dynamic TCB pool is full, or `task_slots[]` is full.
 * @note Acquires arch_irq_lock(). Safe before sched_start() and in task context; not ISR-safe.
 */
int sched_task_create(uint16_t *out_id, void *stack_addr, size_t stack_bytes,
                      uint8_t priority, uint8_t detached,
                      void *(*entry)(void *), void *arg);

/**
 * @brief Creates a task using caller-supplied TCB and stack memory.
 *
 * Does not consume entries from `dyn_tasks[]` or `default_stacks[][]`. Marks the
 * task static, initializes its stack, enqueues it as `TASK_READY`, and preempts
 * if its priority is higher (`<`) than the current task.
 *
 * @param[in,out] tcb         Caller-owned TCB (must remain valid until task exits/is joined).
 * @param[in]     stack_addr  Caller-owned stack buffer (must remain valid for task lifetime).
 * @param[in]     stack_bytes Size of `stack_addr` in bytes (must be `>= 512`).
 * @param[in]     priority    Task priority in `[0, MAX_PRIORITIES - 2]` (`0` = highest).
 * @param[in]     detached    Non-zero to auto-reclaim slot on exit; `0` for joinable.
 * @param[in]     entry       Task entry function (must not be `NULL`).
 * @param[in]     arg         Opaque argument passed to `entry`.
 * @param[out]    out_id      Optional pointer receiving the task ID (`1..MAX_TASKS-1`); may be `NULL`.
 * @retval 0      Task created and made ready.
 * @retval EINVAL `tcb`, `stack_addr`, or `entry` is `NULL`, `stack_bytes < 512`, `priority >= MAX_PRIORITIES - 1`, or `stack_addr` is not 32-byte aligned when `HAS_MPU != 0`.
 * @retval EAGAIN All `MAX_TASKS - 1` user task slots are occupied.
 * @note Acquires arch_irq_lock(). Safe before sched_start() and in task context; not ISR-safe.
 */
int sched_task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes,
                             uint8_t priority, uint8_t detached,
                             void *(*entry)(void *), void *arg, uint16_t *out_id);

/**
 * @brief Terminates the calling task and stores `exit_value` for joiners.
 *
 * If `ENABLE_TASK_JOIN` is non-zero and the task is not detached, transitions to
 * `TASK_DEAD`, records `exit_value`, and wakes any blocked joiner. Otherwise
 * immediately frees the slot (`TASK_UNUSED`). Reschedules and never returns.
 *
 * @param[in] exit_value Exit pointer returned to sched_task_join() (ignored if detached or `ENABLE_TASK_JOIN == 0`).
 * @pre Must be called from a running user task context (not ISR or idle task).
 */
_Noreturn void sched_task_exit(void *exit_value);

/**
 * @brief Waits for task `id` to exit, retrieves its `exit_value`, and reclaims its slot.
 *
 * Blocks the caller (`TASK_BLOCKED`) if the target task has not yet exited.
 * Requires `ENABLE_TASK_JOIN` to be non-zero.
 *
 * @param[in]  id        Target user task ID (`1..MAX_TASKS-1`).
 * @param[out] out_value Optional pointer receiving the target's `exit_value`; may be `NULL`.
 * @retval 0      Target exited and its slot was reclaimed (`TASK_UNUSED`).
 * @retval EINVAL `id == 0`, `id >= MAX_TASKS`, slot is unused, target is self or detached, or another task is already joining `id`.
 * @retval ENOSYS Compiled with `ENABLE_TASK_JOIN == 0`.
 * @note May block; must be called from task context after sched_start() (not ISR-safe).
 */
int sched_task_join(uint16_t id, void **out_value);

/**
 * @brief Marks task `id` as detached so its slot is reclaimed automatically on exit.
 *
 * When `ENABLE_TASK_JOIN` is non-zero and the target task is already `TASK_DEAD`,
 * its slot is reclaimed immediately (`TASK_UNUSED`).
 *
 * @param[in] id Target user task ID (`1..MAX_TASKS-1`).
 * @retval 0      Task marked detached (or reaped if already `TASK_DEAD`).
 * @retval EINVAL `id == 0`, `id >= MAX_TASKS`, or target slot is vacant/`TASK_UNUSED`.
 * @retval EBUSY  Another task is already blocked in sched_task_join() on `id` (`ENABLE_TASK_JOIN != 0`).
 * @note Acquires arch_irq_lock(). Safe in task context.
 */
int sched_task_detach(uint16_t id);

/**
 * @brief Voluntarily yields the CPU to the highest-priority ready task.
 *
 * Re-enqueues the running task at the tail of its priority queue and reschedules,
 * rotating among equal-priority ready tasks.
 *
 * @pre Must be called from task context after sched_start() (not ISR-safe).
 */
void sched_yield(void);

/**
 * @brief Sleeps the calling task for at least `ticks` OS ticks.
 *
 * Inserts the task into the ascending `wake_tick`-ordered sleep list (`TASK_SLEEPING`) until
 * `sched_tick_count + ticks` and reschedules. Calling with `ticks == 0` delegates to
 * sched_yield().
 *
 * @param[in] ticks Minimum number of OS ticks to sleep (`0` yields immediately).
 * @pre Must be called from task context after sched_start() (not ISR-safe).
 */
void sched_sleep_ticks(uint32_t ticks);

/**
 * @brief Returns a pointer to the currently executing task's TCB.
 *
 * @return Active `task_t *`, or `NULL` before sched_start() is called.
 * @note Safe to call from both task and ISR contexts.
 */
static inline task_t *sched_current(void)
{
    return sched_current_task;
}

/**
 * @brief Returns the TCB pointer for task slot `id`.
 *
 * @param[in] id Task slot index (`0` = idle task, `1..MAX_TASKS-1` = user tasks).
 * @return Pointer to `task_t` in `task_slots[id]`, or `NULL` if `id >= MAX_TASKS` or slot is vacant.
 * @note Safe to call from both task and ISR contexts.
 */
task_t *sched_task(uint8_t id);

/**
 * @brief Blocks the calling task on a FIFO wait queue and releases `irq_key`.
 *
 * Appends `sched_current()` to `[head, tail]`, sets its state to `TASK_BLOCKED`,
 * calls `sched_reschedule_locked()`, and restores interrupts via `arch_irq_unlock(irq_key)`
 * once execution resumes.
 *
 * @param[in,out] head    Pointer to wait queue head slot index (`TASK_NONE` when empty).
 * @param[in,out] tail    Pointer to wait queue tail slot index (`TASK_NONE` when empty).
 * @param[in]     irq_key Key obtained from arch_irq_lock(), released after rescheduling.
 * @pre Caller MUST hold arch_irq_lock() (passing its key in `irq_key`) and execute
 *      in task context after sched_start().
 */
void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key);

/**
 * @brief Wakes the first (FIFO) task waiting on `[head, tail]` without rescheduling.
 *
 * Moves the head task to `TASK_READY` and enqueues it without calling
 * `sched_reschedule_locked()`, allowing the caller to enqueue itself on another
 * wait list before yielding (e.g., `pthread_cond_wait()`).
 *
 * @param[in,out] head Pointer to wait queue head slot index.
 * @param[in,out] tail Pointer to wait queue tail slot index.
 * @return `1` if a task was woken with strictly higher priority (`<`) than `sched_current()`, `0` otherwise.
 * @pre Caller MUST hold arch_irq_lock() (or execute inside an interrupt-masked ISR).
 */
int sched_wait_wake_one_nosched(uint8_t *head, uint8_t *tail);

/**
 * @brief Wakes the first (FIFO) task waiting on `[head, tail]`.
 *
 * Moves the head task to `TASK_READY` and enqueues it. Triggers a reschedule if
 * the woken task has strictly higher priority (`<`) than `sched_current()`.
 *
 * @param[in,out] head Pointer to wait queue head slot index.
 * @param[in,out] tail Pointer to wait queue tail slot index.
 * @return `1` if a task was woken, `0` if the wait queue was empty.
 * @pre Caller MUST hold arch_irq_lock() (or execute inside an interrupt-masked ISR).
 */
int sched_wait_wake_one(uint8_t *head, uint8_t *tail);

/**
 * @brief Wakes all tasks waiting on `[head, tail]`.
 *
 * Moves every queued task to `TASK_READY`, clears `[head, tail]` to `TASK_NONE`,
 * and triggers a reschedule if any woken task has higher priority (`<`) than `sched_current()`.
 *
 * @param[in,out] head Pointer to wait queue head slot index.
 * @param[in,out] tail Pointer to wait queue tail slot index.
 * @return Number of tasks woken (`0` if the wait queue was empty).
 * @pre Caller MUST hold arch_irq_lock() (or execute inside an interrupt-masked ISR).
 */
int sched_wait_wake_all(uint8_t *head, uint8_t *tail);

/**
 * @brief Updates a task's effective priority (used for mutex priority inheritance).
 *
 * If `task` is currently `TASK_READY`, moves it from its old ready queue to the
 * new priority queue; otherwise updates `task->priority` in place. Silently ignores
 * `NULL`, unchanged priority, or `priority >= MAX_PRIORITIES - 1`.
 *
 * @param[in,out] task     Target task pointer (no-op if `NULL`).
 * @param[in]     priority New priority in `[0, MAX_PRIORITIES - 2]`.
 * @pre Caller MUST hold arch_irq_lock().
 */
void sched_set_priority(task_t *task, uint8_t priority);

/**
 * @brief Advances the OS tick counter and wakes due sleeping tasks from an ISR.
 *
 * Increments `sched_tick_count`, readies any sleeping tasks whose `wake_tick` has been
 * reached, and pends a reschedule if a higher-priority task is ready (or an
 * equal-priority task when `SCHED_ROUND_ROBIN` is non-zero).
 *
 * @pre Called from the target timer/SysTick ISR on interrupt-driven architectures.
 */
void sched_tick_isr(void);

#endif /* SCHED_H */
