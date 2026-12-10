/**
 * @file kernel/arch/host/arch.c
 * @brief Host (POSIX/Linux) architecture HAL using ucontext_t fibers and CLOCK_MONOTONIC.
 */

#ifndef _GNU_SOURCE
/** @brief Enable GNU/POSIX extensions (ucontext_t, syscall) on Linux/glibc. */
#define _GNU_SOURCE
#endif

#include "../../include/arch.h"
#include "config.h"

#include <stdint.h>
#include <sys/syscall.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

/**
 * @brief Per-task execution metadata stored at the aligned base of a host task stack buffer.
 */
typedef struct
{
    ucontext_t context;      /**< Saved POSIX ucontext_t state for swapcontext(). */
    void *(*entry)(void *);  /**< Task wrapper entry point. */
    void *arg;               /**< Opaque argument passed to @ref entry. */
    void (*on_exit)(void *); /**< Exit callback invoked with @ref entry return value. */
} host_frame_t;

/** @brief Saved host bootstrap context from arch_start_first_task(); restored by arch_stop_scheduler(). */
static ucontext_t boot_context;
/** @brief CLOCK_MONOTONIC epoch timestamp recorded in arch_init() (seconds and nanoseconds). */
static struct timespec boot_time;
/** @brief Simulated IRQ-lock nesting counter (0..UINT32_MAX); fibers yield cooperatively without signal preemption. */
static uint32_t irq_depth;

/**
 * @brief Reads the host CLOCK_MONOTONIC clock via clock_gettime() (vDSO).
 * @param ts Destination timespec populated with current monotonic time.
 */
static void host_read_monotonic(struct timespec *ts)
{
    clock_gettime(CLOCK_MONOTONIC, ts);
}

/**
 * @brief Trampoline invoked by makecontext() to start a host task fiber.
 * @param hi Upper 32 bits of the host_frame_t pointer.
 * @param lo Lower 32 bits of the host_frame_t pointer.
 * @note Splits the pointer across two 32-bit arguments because POSIX makecontext() passes int-sized args.
 */
static void host_task_trampoline(uint32_t hi, uint32_t lo)
{
    uintptr_t raw = ((uintptr_t)hi << 32) | (uintptr_t)lo;
    host_frame_t *frame = (host_frame_t *)raw;
    void *ret = frame->entry(frame->arg);
    if (frame->on_exit)
    {
        frame->on_exit(ret);
    }
}

void arch_init(void)
{
    irq_depth = 0;
    host_read_monotonic(&boot_time);
}

uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *))
{
    /* Place 16-byte aligned host_frame_t at the bottom of the buffer and give the remainder to uc_stack. */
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

    /* Pass pointer as two 32-bit halves to match makecontext() varargs ABI on 64-bit hosts. */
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

#if ENABLE_STACK_GUARD
/** @brief Magic canary word placed at the bottom of `uc_stack` to detect overflow. */
#define STACK_GUARD_CANARY 0xA5A55A5Au

/**
 * @brief Computes the host stack-guard canary address immediately above `host_frame_t`.
 * @param stack_base Lowest address of the allocated task stack buffer.
 * @return Byte address of the 4-byte canary word at the bottom of `uc_stack`.
 */
static uintptr_t host_stack_guard_addr(const void *stack_base)
{
    uintptr_t aligned = ((uintptr_t)stack_base + 15u) & ~(uintptr_t)15u;
    size_t hdr_bytes = (sizeof(host_frame_t) + 15u) & ~(size_t)15u;
    return aligned + hdr_bytes;
}

void arch_stack_guard_init(void *stack_base, size_t stack_bytes)
{
    (void)stack_bytes;
    *(volatile uint32_t *)host_stack_guard_addr(stack_base) = STACK_GUARD_CANARY;
}

int arch_stack_guard_check(const void *stack_base, const uint32_t *stack_ptr)
{
    (void)stack_ptr;
    return *(const volatile uint32_t *)host_stack_guard_addr(stack_base) == STACK_GUARD_CANARY;
}
#endif
