/**
 * @file kernel/include/errno.h
 * @brief Standard error code definitions and per-task errno accessor.
 */

#ifndef ERRNO_H
#define ERRNO_H

/**
 * @brief Returns a pointer to the calling task's `errno` slot.
 *
 * When `ENABLE_TASK_ERRNO` is non-zero and the scheduler has started, returns
 * `&current_task->task_errno`. Otherwise (before sched_start() or when
 * `ENABLE_TASK_ERRNO == 0`), returns the shared kernel `boot_errno` slot.
 *
 * @return Non-NULL pointer to the active `int` error slot.
 * @note Safe to call in boot, task, and ISR contexts (though ISRs modify the interrupted context's slot).
 */
int *errno_location(void);

/** @brief Modifiable lvalue expanding to the calling task's (or boot) `errno` variable. */
#define errno (*errno_location())

/** @brief Operation not permitted (e.g., unlocking a mutex not owned by the caller). */
#define EPERM     1
/** @brief No such file, directory, or registered device. */
#define ENOENT    2
/** @brief Input/output error. */
#define EIO       5
/** @brief Bad file descriptor or invalid open access mode. */
#define EBADF     9
/** @brief Resource temporarily unavailable (e.g., task slot or dynamic pool exhausted). */
#define EAGAIN    11
/** @brief Out of memory or descriptor slots (e.g., `open()` when `MAX_FILES == 0`). */
#define ENOMEM    12
/** @brief Permission denied. */
#define EACCES    13
/** @brief Device or resource busy (e.g., locked mutex or waited condition variable). */
#define EBUSY     16
/** @brief Invalid argument (e.g., `NULL` pointer, invalid ID, out-of-range priority, or small stack). */
#define EINVAL    22
/** @brief Function not implemented (e.g., join disabled via `ENABLE_TASK_JOIN == 0`). */
#define ENOSYS    38
/** @brief Operation timed out. */
#define ETIMEDOUT 110

#endif /* ERRNO_H */
