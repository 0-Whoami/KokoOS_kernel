/**
 * @file kernel/include/sched.h
 * @brief Priority-preemptive tickless deadline scheduler, task lifecycle, and wait queues.
 */

#ifndef SCHED_H
#define SCHED_H

#include "kernel_config.h"
#include "kernel_status.h"
#include <stddef.h>
#include <stdint.h>

/** @brief Sentinel task slot index indicating no task or empty queue link (`0` = idle / none; user tasks use `1..MAX_TASKS-1`). */
#define TASK_NONE 0u

/** @brief Opaque native task identifier (`0` = idle, `1..MAX_TASKS-1` = user tasks). */
typedef uint16_t task_id_t;

#if ENABLE_SYNC && MUTEX_PRIORITY_INHERIT
struct mutex;
#endif

/**
 * @brief Lifecycle states of a kernel task control block (`task_t`).
 */
typedef enum {
    TASK_UNUSED = 0, /**< Slot is free/unallocated or already reclaimed. */
    TASK_READY,      /**< Runnable and linked into a priority ready queue. */
    TASK_RUNNING,    /**< Currently executing on the CPU (`sched_current()`). */
    TASK_BLOCKED,    /**< Waiting on a synchronization object or task_join(). */
    TASK_SLEEPING,   /**< Waiting on the deadline queue until `deadline`. */
    TASK_DEAD,       /**< Exited via task_exit(); awaiting task_join() (`ENABLE_TASK_JOIN != 0`). */
} task_state_t;

/**
 * @brief Kernel Task Control Block (TCB) representing one scheduled task.
 */
typedef struct task {
    uint32_t     *stack_ptr;     /**< Saved stack pointer (must remain at offset 0). */
#if ENABLE_STACK_GUARD || HAS_MPU
    void         *stack_base;    /**< Lowest address of the task stack buffer. */
#endif
    uint64_t      deadline;      /**< Absolute wake deadline in `COUNTER_HZ` ticks (`TASK_SLEEPING`). */
#if ENABLE_TASK_JOIN
    void         *exit_value;    /**< Exit value stored when `TASK_DEAD` for task_join(). */
#endif
#if ENABLE_TASK_ERRNO
    int           task_errno;    /**< Per-task error slot when `ENABLE_TASK_ERRNO != 0`. */
#endif
#if ENABLE_SYNC && MUTEX_PRIORITY_INHERIT
    struct mutex *held_mutexes;  /**< Intrusive list of mutexes currently owned by this task. */
#endif
    uint8_t       id;            /**< Task slot index in `task_slots[]` (`0` = idle). */
    uint8_t       priority;      /**< Current effective priority (`0` = highest, `MAX_PRIORITIES-1` = idle). */
#if MUTEX_PRIORITY_INHERIT
    uint8_t       base_priority; /**< Base priority before any mutex priority inheritance boost. */
#endif
    uint8_t       state;         /**< Current lifecycle state (`task_state_t`). */
    uint8_t       flags;         /**< Internal flags (`0x01` = detached, `0x02` = static storage). */
    uint8_t       next;          /**< Next task slot index in ready or wait queue (`TASK_NONE` if none). */
    uint8_t       prev;          /**< Previous task slot index in ready or wait queue (`TASK_NONE` if none). */
    uint8_t       timer_next;    /**< Next task slot index in deadline queue (`TASK_NONE` if none). */
    uint8_t       timer_prev;    /**< Previous task slot index in deadline queue (`TASK_NONE` if none). */
    uint8_t      *wait_head;     /**< Head pointer for timed wait cancellation on expiry (`NULL` if none). */
    uint8_t      *wait_tail;     /**< Tail pointer for timed wait cancellation on expiry (`NULL` if none). */
    int           wait_rc;       /**< Status delivered to timed waiter (`K_OK` or `K_ETIMEDOUT`). */
#if ENABLE_TASK_JOIN
    uint8_t       joiner;        /**< Slot index of task blocked in task_join() (`TASK_NONE` if none). */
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
 * @param name        Identifier prefix generating `<name>_tcb` and `<name>_stack`.
 * @param stack_bytes Stack buffer size in bytes (`>= 512u`, `TASK_STACK_ALIGN`-aligned).
 */
#define TASK_DEFINE(name, stack_bytes)                                                  \
    _Static_assert((stack_bytes) >= 512u, "Task stack must be >= 512 bytes");           \
    _Static_assert(((stack_bytes) % TASK_STACK_ALIGN) == 0u,                            \
                   "Task stack size must be a multiple of TASK_STACK_ALIGN");           \
    static task_t name##_tcb;                                                           \
    static TASK_STACK_DEFINE(name##_stack, (stack_bytes))

/** @brief Currently executing task TCB (`NULL` before sched_start()). */
extern task_t *sched_current_task;
/** @brief Task TCB queued for deferred ARM PendSV context switch (`NULL` if none). */
extern task_t *sched_pending_next_task;

/** @brief Idle hook callback type invoked outside kernel IRQ lock around idle sleep. */
typedef void (*sched_idle_hook_t)(void);

/** @brief Stack-overflow fault callback type invoked with interrupts masked. */
typedef void (*sched_overflow_hook_t)(task_t *task);

/**
 * @brief Registers explicit OS/board idle enter/exit hooks (replaces weak kernel hooks).
 *
 * @param[in] on_enter Callback invoked before entering idle wait (may be `NULL`).
 * @param[in] on_exit  Callback invoked after waking from idle wait (may be `NULL`).
 */
void sched_set_idle_hooks(sched_idle_hook_t on_enter, sched_idle_hook_t on_exit);

/**
 * @brief Registers a custom stack-overflow fault handler (`ENABLE_STACK_GUARD != 0`).
 *
 * @param[in] handler Callback invoked on guard check failure, or `NULL` for default halt/trap.
 */
void sched_set_overflow_handler(sched_overflow_hook_t handler);

/**
 * @brief Initializes scheduler queues, task slot table, and the idle task.
 *
 * @pre Must be called once at boot before any other kernel API.
 */
void sched_init(void);

/**
 * @brief Starts task scheduling by transferring control to the highest-priority ready task.
 *
 * @pre sched_init() has completed.
 */
void sched_start(void);

/**
 * @brief Creates a statically allocated task and makes it runnable.
 *
 * @param[in]  tcb         Caller-owned TCB storage (must not be `NULL`).
 * @param[in]  stack_addr  Caller-owned stack buffer aligned to `TASK_STACK_ALIGN`.
 * @param[in]  stack_bytes Size of `stack_addr` in bytes (`>= 512`).
 * @param[in]  priority    Task priority in `[0, MAX_PRIORITIES - 2]` (`0` = highest).
 * @param[in]  detached    Non-zero to auto-reclaim slot on exit; `0` for joinable.
 * @param[in]  entry       Task entry function (must not be `NULL`).
 * @param[in]  arg         Opaque argument passed to `entry`.
 * @param[out] out_id      Optional pointer receiving assigned `task_id_t` (`NULL` allowed).
 * @retval K_OK     Task created and made ready.
 * @retval K_EINVAL Invalid pointer, priority, stack size, or stack alignment.
 * @retval K_EAGAIN No free task slot available in `task_slots[]`.
 */
int task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes,
                       uint8_t priority, uint8_t detached,
                       void *(*entry)(void *), void *arg, task_id_t *out_id);

/**
 * @brief Creates a pooled dynamic task (`ENABLE_DYN_TASK != 0`).
 *
 * @param[out] out_id      Optional pointer receiving assigned `task_id_t`.
 * @param[in]  stack_addr  Optional stack buffer (`NULL` uses pooled `DEFAULT_STACK_SIZE` stack).
 * @param[in]  stack_bytes Size of `stack_addr` in bytes (`>= 512` when `stack_addr != NULL`).
 * @param[in]  priority    Task priority in `[0, MAX_PRIORITIES - 2]`.
 * @param[in]  detached    Non-zero for detached; `0` for joinable.
 * @param[in]  entry       Task entry function (must not be `NULL`).
 * @param[in]  arg         Opaque argument passed to `entry`.
 * @retval K_OK     Task created.
 * @retval K_EINVAL Invalid argument.
 * @retval K_EAGAIN Dynamic pool or task slot table full.
 * @retval K_ENOSYS Dynamic task module disabled (`ENABLE_DYN_TASK == 0`).
 */
int task_create(task_id_t *out_id, void *stack_addr, size_t stack_bytes,
                uint8_t priority, uint8_t detached,
                void *(*entry)(void *), void *arg);

/**
 * @brief Terminates the calling task and delivers @p exit_value to any joiner.
 *
 * @param[in] exit_value Return value stored for task_join() when joinable.
 */
_Noreturn void task_exit(void *exit_value);

/**
 * @brief Blocks until task @p id exits and reclaims its slot (`ENABLE_TASK_JOIN != 0`).
 *
 * @param[in]  id        Target task ID (`1..MAX_TASKS-1`).
 * @param[out] out_value Optional pointer receiving `exit_value`.
 * @retval K_OK     Target joined and reclaimed.
 * @retval K_EINVAL Invalid/self/detached ID or another task already joining.
 * @retval K_ENOSYS Join module disabled (`ENABLE_TASK_JOIN == 0`).
 */
int task_join(task_id_t id, void **out_value);

/**
 * @brief Marks task @p id detached so its slot reclaims automatically on exit (`ENABLE_TASK_JOIN != 0`).
 *
 * @param[in] id Target task ID (`1..MAX_TASKS-1`).
 * @retval K_OK     Task detached (or reclaimed immediately if already `TASK_DEAD`).
 * @retval K_EINVAL Invalid or unused task ID.
 * @retval K_EBUSY  Another task is currently blocked in task_join().
 * @retval K_ENOSYS Join module disabled (`ENABLE_TASK_JOIN == 0`).
 */
int task_detach(task_id_t id);

/**
 * @brief Returns the `task_id_t` of the currently executing task (`0` before sched_start()).
 *
 * @return Current task ID.
 */
task_id_t task_self(void);

/**
 * @brief Yields the CPU to the next ready task of equal or higher priority.
 */
void task_yield(void);

/**
 * @brief Returns the current monotonic counter timestamp in `COUNTER_HZ` ticks.
 *
 * @return Monotonic tick count since sched_init().
 */
uint64_t time_now_ticks(void);

/**
 * @brief Returns the current monotonic elapsed time in microseconds.
 *
 * @return Monotonic microseconds since sched_init().
 */
uint64_t time_now_us(void);

/**
 * @brief Converts microseconds @p us to counter ticks with checked overflow.
 *
 * Rounds sub-tick non-zero durations up to `1` tick so non-zero sleeps never vanish.
 *
 * @param[in]  us        Duration in microseconds.
 * @param[out] out_ticks Resulting duration in `COUNTER_HZ` ticks.
 * @retval K_OK        Conversion succeeded.
 * @retval K_EINVAL    `out_ticks` is `NULL`.
 * @retval K_EOVERFLOW Result exceeds `UINT64_MAX`.
 */
int time_us_to_ticks(uint64_t us, uint64_t *out_ticks);

/**
 * @brief Suspends the calling task until absolute counter timestamp @p abs_tick.
 *
 * @param[in] abs_tick Absolute monotonic deadline in `COUNTER_HZ` ticks.
 */
void task_sleep_until(uint64_t abs_tick);

/**
 * @brief Suspends the calling task for @p ticks counter ticks (`0` yields).
 *
 * @param[in] ticks Relative sleep duration in `COUNTER_HZ` ticks.
 * @retval K_OK        Slept until deadline (or yielded when `ticks == 0`).
 * @retval K_EOVERFLOW `now + ticks` overflows `UINT64_MAX`.
 */
int task_sleep_ticks(uint64_t ticks);

/**
 * @brief Suspends the calling task for @p us microseconds (`0` yields).
 *
 * @param[in] us Relative sleep duration in microseconds.
 * @retval K_OK        Slept until deadline (or yielded when `us == 0`).
 * @retval K_EOVERFLOW Duration overflows `uint64_t` ticks or deadline.
 */
int task_sleep_us(uint64_t us);

/**
 * @brief Returns the currently executing task TCB (`NULL` before sched_start()).
 *
 * @return Pointer to current `task_t`.
 */
static inline task_t *sched_current(void)
{
    return sched_current_task;
}

/**
 * @brief Looks up a task TCB pointer by slot index (`0..MAX_TASKS-1`).
 *
 * @param[in] id Slot index.
 * @return Pointer to `task_t`, or `NULL` if out of range or unoccupied.
 */
task_t *sched_task(uint8_t id);

/**
 * @brief Blocks the calling task on wait queue `[head, tail]` and releases @p irq_key.
 *
 * @param[in,out] head    Wait queue head slot index.
 * @param[in,out] tail    Wait queue tail slot index.
 * @param[in]     irq_key IRQ lock key held by caller (restored upon wakeup).
 * @pre Caller holds arch_irq_lock().
 */
void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key);

/**
 * @brief Blocks the calling task on `[head, tail]` until woken or @p abs_deadline expires.
 *
 * @param[in,out] head         Wait queue head slot index.
 * @param[in,out] tail         Wait queue tail slot index.
 * @param[in]     abs_deadline Absolute deadline in `COUNTER_HZ` ticks.
 * @param[in]     irq_key      IRQ lock key held by caller.
 * @retval K_OK        Woken by signal/wake before deadline.
 * @retval K_ETIMEDOUT Deadline expired before wakeup.
 * @pre Caller holds arch_irq_lock().
 */
int sched_wait_enqueue_until(uint8_t *head, uint8_t *tail, uint64_t abs_deadline, uint32_t irq_key);

/**
 * @brief Wakes the head waiter on `[head, tail]` without rescheduling.
 *
 * @param[in,out] head Wait queue head slot index.
 * @param[in,out] tail Wait queue tail slot index.
 * @return Non-zero if woken task has higher priority than `sched_current()`, `0` otherwise.
 * @pre Caller holds arch_irq_lock().
 */
int sched_wait_wake_one_nosched(uint8_t *head, uint8_t *tail);

/**
 * @brief Wakes the head waiter on `[head, tail]` and reschedules if higher priority.
 *
 * @param[in,out] head Wait queue head slot index.
 * @param[in,out] tail Wait queue tail slot index.
 * @return `1` if a waiter was woken, `0` if empty.
 * @pre Caller holds arch_irq_lock().
 */
int sched_wait_wake_one(uint8_t *head, uint8_t *tail);

/**
 * @brief Wakes all waiters on `[head, tail]` and reschedules if any has higher priority.
 *
 * @param[in,out] head Wait queue head slot index.
 * @param[in,out] tail Wait queue tail slot index.
 * @return Number of waiters woken.
 * @pre Caller holds arch_irq_lock().
 */
int sched_wait_wake_all(uint8_t *head, uint8_t *tail);

/**
 * @brief Updates @p task's effective priority and repositions it if `TASK_READY`.
 *
 * @param[in,out] task     Target task TCB.
 * @param[in]     priority New priority (`0..MAX_PRIORITIES-2`).
 * @pre Caller holds arch_irq_lock().
 */
void sched_set_priority(task_t *task, uint8_t priority);

/**
 * @brief One-shot hardware deadline interrupt entry point invoked by the timer ISR.
 *
 * Expires due deadlines/timed waits, rotates round-robin if needed, re-arms the
 * next earliest deadline, and requests a reschedule if required.
 */
void sched_timer_isr(void);

#if ENABLE_PERIODIC_TICK
/**
 * @brief Optional periodic tick ISR entry point (`ENABLE_PERIODIC_TICK == 1` only).
 */
void sched_tick_isr(void);
#endif

#if ENABLE_TASK_ERRNO
/**
 * @brief Returns a pointer to the calling task's `task_errno` slot (or boot fallback).
 *
 * @return Non-NULL pointer to integer error slot.
 */
int *task_errno_ptr(void);
#endif

#endif /* SCHED_H */
