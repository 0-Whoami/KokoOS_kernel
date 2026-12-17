/**
 * @file kernel/include/kernel/task_layout.h
 * @brief Kernel Task Control Block (`task_t`) layout, states, and section packing invariants.
 */

#ifndef KERNEL_TASK_LAYOUT_H
#define KERNEL_TASK_LAYOUT_H

#include <kernel/config.h>
#include <kernel/time.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Sentinel task slot index indicating no task or empty queue link (`0` = idle / none). */
#define TASK_NONE 0u

/** @brief Opaque native task identifier (`0` = idle, `>= 1` = user tasks). */
typedef uint16_t task_id_t;

#if ENABLE_SYNC && MUTEX_PRIORITY_INHERIT
struct mutex;
#endif
struct waitq;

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
 *
 * Fields are ordered by descending natural alignment so contiguous `.bss.tcbs.*`
 * placement indexes via `&__start_tcbs[id]` cleanly without array-stride mismatch.
 */
typedef struct task {
    uint32_t     *stack_ptr;     /**< Saved stack pointer (must remain at offset 0). */
#if ENABLE_STACK_GUARD || HAS_MPU
    void         *stack_base;    /**< Lowest address of the task stack buffer. */
#endif
#if ENABLE_TASK_JOIN
    void         *exit_value;    /**< Exit value stored when `TASK_DEAD` for task_join(). */
#endif
#if ENABLE_SYNC && MUTEX_PRIORITY_INHERIT
    struct mutex *held_mutexes;  /**< Intrusive list of mutexes currently owned by this task. */
#endif
    struct waitq *waitq;         /**< Active timed wait queue pointer (`NULL` if none). */
    tick_t        deadline;      /**< Absolute wake deadline in `COUNTER_HZ` ticks (`TASK_SLEEPING`). */
#if ENABLE_TASK_ERRNO
    int           task_errno;    /**< Per-task error slot when `ENABLE_TASK_ERRNO != 0`. */
#endif
    uint8_t       id;            /**< Contiguous TCB index in `[__start_tcbs, __stop_tcbs)` (`0` = idle). */
    uint8_t       priority;      /**< Current effective priority (`0` = highest, `MAX_PRIORITIES-1` = idle). */
#if MUTEX_PRIORITY_INHERIT
    uint8_t       base_priority; /**< Base priority before any mutex priority inheritance boost. */
#endif
    uint8_t       state;         /**< Current lifecycle state (`task_state_t`). */
    uint8_t       flags;         /**< Internal flags (detached, static, timed, timedout). */
    uint8_t       next;          /**< Next task index in ready or wait queue (`TASK_NONE` if none). */
    uint8_t       prev;          /**< Previous task index in ready or wait queue (`TASK_NONE` if none). */
    uint8_t       timer_next;    /**< Next task index in deadline queue (`TASK_NONE` if none). */
    uint8_t       timer_prev;    /**< Previous task index in deadline queue (`TASK_NONE` if none). */
#if ENABLE_TASK_JOIN
    uint8_t       joiner;        /**< Index of task blocked in task_join() (`TASK_NONE` if none). */
#endif
} task_t;

#ifdef __cplusplus
static_assert((sizeof(task_t) % alignof(task_t)) == 0u,
              "task_t size must be a multiple of its alignment");
#else
_Static_assert((sizeof(task_t) % _Alignof(task_t)) == 0u,
               "task_t size must be a multiple of its alignment");
#endif

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_TASK_LAYOUT_H */
