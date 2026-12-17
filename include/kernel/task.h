/**
 * @file kernel/include/kernel/task.h
 * @brief Public kernel task types, static storage macros, and lifecycle APIs.
 */

#ifndef KERNEL_TASK_H
#define KERNEL_TASK_H

#include <kernel/config.h>
#include <kernel/status.h>
#include <kernel/time.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** @brief Sentinel task slot index indicating no task or empty queue link (`0` = idle / none). */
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
    tick_t        deadline;      /**< Absolute wake deadline in `COUNTER_HZ` ticks (`TASK_SLEEPING`). */
#if ENABLE_TASK_JOIN
    void         *exit_value;    /**< Exit value stored when `TASK_DEAD` for task_join(). */
#endif
#if ENABLE_TASK_ERRNO
    int           task_errno;    /**< Per-task error slot when `ENABLE_TASK_ERRNO != 0`. */
#endif
#if ENABLE_SYNC && MUTEX_PRIORITY_INHERIT
    struct mutex *held_mutexes;  /**< Intrusive list of mutexes currently owned by this task. */
#endif
    uint8_t       id;            /**< Task slot index in `sched_slots[]` (`0` = idle). */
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
    int           wait_rc;       /**< Status delivered to timed waiter (`EOK` or `-ETIMEDOUT`). */
#if ENABLE_TASK_JOIN
    uint8_t       joiner;        /**< Slot index of task blocked in task_join() (`TASK_NONE` if none). */
#endif
} task_t;

#ifdef __cplusplus
#define TASK_STATIC_ASSERT_(c, m) static_assert((c), m)
#else
#define TASK_STATIC_ASSERT_(c, m) _Static_assert((c), m)
#endif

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
    TASK_STATIC_ASSERT_((stack_bytes) >= 512u, "Task stack must be >= 512 bytes");      \
    TASK_STATIC_ASSERT_(((stack_bytes) % TASK_STACK_ALIGN) == 0u,                       \
                        "Task stack size must be a multiple of TASK_STACK_ALIGN");      \
    static task_t name##_tcb;                                                           \
    static TASK_STACK_DEFINE(name##_stack, (stack_bytes))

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
 * @retval EOK     Task created and made ready.
 * @retval -EINVAL Invalid pointer, priority, stack size, or stack alignment.
 * @retval -EAGAIN No free task slot available.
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
 * @retval EOK     Task created.
 * @retval -EINVAL Invalid argument.
 * @retval -EAGAIN Dynamic pool or task slot table full.
 * @retval -ENOSYS Dynamic task module disabled (`ENABLE_DYN_TASK == 0`).
 */
int task_create(task_id_t *out_id, void *stack_addr, size_t stack_bytes,
                uint8_t priority, uint8_t detached,
                void *(*entry)(void *), void *arg);

/**
 * @brief Terminates the calling task and delivers @p exit_value to any joiner.
 *
 * @param[in] exit_value Return value stored for task_join() when joinable.
 */
#ifdef __cplusplus
[[noreturn]] void task_exit(void *exit_value);
#else
_Noreturn void task_exit(void *exit_value);
#endif

/**
 * @brief Blocks until task @p id exits and reclaims its slot (`ENABLE_TASK_JOIN != 0`).
 *
 * @param[in]  id        Target task ID (`1..MAX_TASKS-1`).
 * @param[out] out_value Optional pointer receiving `exit_value`.
 * @retval EOK     Target joined and reclaimed.
 * @retval -EINVAL Invalid/self/detached ID or another task already joining.
 * @retval -ENOSYS Join module disabled (`ENABLE_TASK_JOIN == 0`).
 */
int task_join(task_id_t id, void **out_value);

/**
 * @brief Marks task @p id detached so its slot reclaims automatically on exit (`ENABLE_TASK_JOIN != 0`).
 *
 * @param[in] id Target task ID (`1..MAX_TASKS-1`).
 * @retval EOK     Task detached (or reclaimed immediately if already `TASK_DEAD`).
 * @retval -EINVAL Invalid or unused task ID.
 * @retval -EBUSY  Another task is currently blocked in task_join().
 * @retval -ENOSYS Join module disabled (`ENABLE_TASK_JOIN == 0`).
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

#if ENABLE_TASK_ERRNO
/**
 * @brief Returns a pointer to the calling task's `task_errno` slot (or boot fallback).
 *
 * @return Non-NULL pointer to integer error slot.
 */
int *task_errno_ptr(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_TASK_H */
