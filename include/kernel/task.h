/**
 * @file kernel/include/kernel/task.h
 * @brief Public kernel task types, static storage macros, and lifecycle APIs.
 */

#ifndef KERNEL_TASK_H
#define KERNEL_TASK_H

#include <kernel/config.h>
#include <kernel/status.h>
#include <kernel/task_layout.h>
#include <kernel/time.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef __cplusplus
#define TASK_ALIGNOF_(t)         alignof(t)
#define TASK_STATIC_ASSERT_(c, m) static_assert((c), m)
#else
#define TASK_ALIGNOF_(t)         KERNEL_ALIGNOF(t)
#define TASK_STATIC_ASSERT_(c, m) KERNEL_STATIC_ASSERT((c), m)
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
 * @brief Defines static section-placed TCB (`<name>_tcb`) and stack (`<name>_stack`).
 *
 * Places `<name>_tcb` in `.bss.tcbs.1` aligned to `task_t`'s natural alignment so
 * task_create_static() derives its contiguous index from `(tcb - __start_tcbs)`.
 *
 * @param name        Identifier prefix generating `<name>_tcb` and `<name>_stack`.
 * @param stack_bytes Stack buffer size in bytes (`>= 512u`, `TASK_STACK_ALIGN`-aligned).
 */
#define TASK_DEFINE(name, stack_bytes)                                                  \
    TASK_STATIC_ASSERT_((stack_bytes) >= 512u, "Task stack must be >= 512 bytes");      \
    TASK_STATIC_ASSERT_(((stack_bytes) % TASK_STACK_ALIGN) == 0u,                       \
                        "Task stack size must be a multiple of TASK_STACK_ALIGN");      \
    static task_t name##_tcb                                                            \
        __attribute__((section(".bss.tcbs.1"), used, aligned(TASK_ALIGNOF_(task_t))));  \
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
KERNEL_NORETURN void task_exit(void *exit_value);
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
