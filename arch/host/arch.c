#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "../../include/arch.h"
#include "config.h"

#include <stdint.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

typedef struct
{
    ucontext_t context;
    void (*entry)(void *);
    void *arg;
    void (*on_exit)(void);
} host_frame_t;

static ucontext_t boot_context;
static struct timespec boot_time;
static uint32_t irq_depth;

static void host_read_monotonic(struct timespec *ts)
{
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, ts);
}

static void host_task_trampoline(uint32_t hi, uint32_t lo)
{
    uintptr_t raw = ((uintptr_t)hi << 32) | (uintptr_t)lo;
    host_frame_t *frame = (host_frame_t *)raw;
    frame->entry(frame->arg);
    if (frame->on_exit)
    {
        frame->on_exit();
    }
}

void arch_init(void)
{
    irq_depth = 0;
    host_read_monotonic(&boot_time);
}

uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void (*entry)(void *), void *arg,
                          void (*on_exit)(void))
{
    uintptr_t aligned = ((uintptr_t)stack_base + 15u) & ~(uintptr_t)15u;
    size_t pad = (size_t)(aligned - (uintptr_t)stack_base);
    host_frame_t *frame = (host_frame_t *)aligned;
    size_t hdr_bytes = (sizeof(host_frame_t) + 15u) & ~(size_t)15u;

    getcontext(&frame->context);
    frame->context.uc_stack.ss_sp = (uint8_t *)aligned + hdr_bytes;
    frame->context.uc_stack.ss_size = stack_bytes - pad - hdr_bytes;
    frame->context.uc_link = NULL;
    frame->entry = entry;
    frame->arg = arg;
    frame->on_exit = on_exit;

    uintptr_t ptr = (uintptr_t)frame;
    uint32_t hi = (uint32_t)(ptr >> 32);
    uint32_t lo = (uint32_t)(ptr & 0xFFFFFFFFu);
    makecontext(&frame->context, (void (*)(void))host_task_trampoline, 2, hi, lo);

    return (uint32_t *)&frame->context;
}

void arch_start_first_task(uint32_t *first_sp)
{
    swapcontext(&boot_context, (ucontext_t *)first_sp);
}

void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)
{
    ucontext_t *prev = (ucontext_t *)(*from_sp);
    ucontext_t *next = (ucontext_t *)to_sp;
    if (prev != next)
    {
        swapcontext(prev, next);
    }
}

_Noreturn void arch_stop_scheduler(void)
{
    setcontext(&boot_context);
    __builtin_unreachable();
}

void arch_yield(void)
{
    /* Synchronous scheduling on host happens inside sched_reschedule_locked(). */
}

uint32_t arch_irq_lock(void)
{
    uint32_t prev = irq_depth;
    irq_depth++;
    return prev;
}

void arch_irq_unlock(uint32_t key)
{
    irq_depth = key;
}

void arch_idle_sleep(uint32_t ticks)
{
    if (ticks == 0)
    {
        ticks = 1;
    }
    struct timespec req;
    req.tv_sec = (time_t)(ticks / TICK_HZ);
    req.tv_nsec = (long)((ticks % TICK_HZ) * (1000000000L / TICK_HZ));
    syscall(SYS_clock_nanosleep, CLOCK_MONOTONIC, 0, &req, NULL);
}

uint32_t arch_tick_now(void)
{
    struct timespec now;
    host_read_monotonic(&now);
    int64_t sec = (int64_t)now.tv_sec - (int64_t)boot_time.tv_sec;
    int64_t nsec = (int64_t)now.tv_nsec - (int64_t)boot_time.tv_nsec;
    int64_t total_ns = sec * 1000000000LL + nsec;
    if (total_ns <= 0)
    {
        return 0;
    }
    return (uint32_t)(total_ns / (1000000000LL / TICK_HZ));
}

__attribute__((weak)) uint32_t *arch_prepare_next_task(uint32_t *current_sp)
{
    return current_sp;
}
