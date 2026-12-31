/**
 * @file kernel/src/sched_port_host.c
 * @brief Host scheduler-port lifecycle and idle-fiber services.
 */

#include "sched_priv.h"
#include <kernel/arch.h>

/** @brief Static host idle fiber TCB at task-table slot zero. */
task_t sched_idle_task
    __attribute__((section(".bss.tcbs.0"), used, aligned(alignof(task_t))));

/** @brief Host idle fiber stack. */
static uint8_t idle_stack[IDLE_STACK_SIZE] __attribute__((aligned(TASK_STACK_ALIGN)));

/** @brief Live user tasks, excluding the idle fiber. */
static uint16_t active_user_tasks;

void sched_port_reset_state(void)
{
    active_user_tasks = 0u;
}

void sched_port_prepare_idle(void *(*idle_entry)(void *))
{
    sched_task_setup(&sched_idle_task, idle_stack, IDLE_STACK_SIZE,
                     IDLE_PRIORITY, TASK_FLAG_DETACHED | TASK_FLAG_STATIC,
                     idle_entry, NULL);
}

void sched_port_task_created(void)
{
    active_user_tasks++;
}

void sched_port_task_exited(void)
{
    active_user_tasks--;
}

int sched_port_has_user_tasks(void)
{
    return active_user_tasks != 0u;
}

void sched_port_idle_wait(void)
{
    arch_idle_wait();
}

[[noreturn]] void sched_port_park_after_exit(void)
{
    for (;;) {
        uint32_t key = arch_irq_lock();
        arch_idle_wait();
        arch_irq_unlock(key);
    }
}

[[noreturn]] void sched_port_stack_fault(void)
{
    __builtin_trap();
}
