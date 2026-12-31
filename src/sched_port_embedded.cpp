/**
 * @file kernel/src/sched_port_embedded.c
 * @brief Embedded scheduler-port lifecycle and idle-loop services.
 */

#include "sched_priv.h"
#include <kernel/arch.h>
#include <kernel/board.h>

__attribute__((weak)) void board_timer_init(void)
{
}

void sched_port_reset_state(void)
{
}

void sched_port_prepare_idle(void *(*idle_entry)(void *))
{
    (void)idle_entry;
}

void sched_port_task_created(void)
{
}

void sched_port_task_exited(void)
{
}

int sched_port_has_user_tasks(void)
{
    return 1;
}

void sched_port_idle_wait(void)
{
    arch_idle_loop();
}

[[noreturn]] void sched_port_park_after_exit(void)
{
    for (;;) {
        __asm__ volatile("wfi");
    }
}

[[noreturn]] void sched_port_stack_fault(void)
{
    arch_stop_scheduler();
}
