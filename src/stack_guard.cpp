/**
 * @file kernel/src/stack_guard.c
 * @brief Optional stack-overflow canary fault dispatch (`ENABLE_STACK_GUARD`).
 */

#include "sched_priv.h"
#include <kernel/arch.h>

__attribute__((weak)) void sched_overflow_notify(task_t *task)
{
    (void)task;
    sched_port_stack_fault();
}
