/**
 * @file kernel/modules/task_errno.c
 * @brief Optional per-task error slot storage (`ENABLE_TASK_ERRNO`).
 */

#include "../src/sched_internal.h"

#if ENABLE_TASK_ERRNO

/** @brief Fallback error slot before sched_start(). */
int sched_boot_errno;

int *task_errno_ptr(void)
{
    return sched_current_task ? &sched_current_task->task_errno : &sched_boot_errno;
}

#endif /* ENABLE_TASK_ERRNO */
