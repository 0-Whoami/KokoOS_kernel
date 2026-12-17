/**
 * @file kernel/arch/host/src/arch.c
 * @brief Host (POSIX/Linux) architecture HAL with ucontext_t fibers and CLOCK_MONOTONIC / fake-clock support.
 */

#ifndef _GNU_SOURCE
/** @brief Enable GNU/POSIX extensions (`ucontext_t`, `syscall`) on Linux/glibc. */
#define _GNU_SOURCE
#endif

#include <kernel/internal/arch.h>
#include <kernel/internal/debug.h>
#include "../../../tests/hooks.h"

#include <stdint.h>
#include <sys/syscall.h>
#include <time.h>
#if !defined(__x86_64__) || defined(__ILP32__)
#include <ucontext.h>
#endif
#include <unistd.h>

#if defined(__x86_64__) && !defined(__ILP32__)
/** @brief Fast x86_64 SysV ABI callee-saved context frame placed at stack base. */
typedef struct {
    void *rsp;                /**< Saved stack pointer. */
    void *(*entry)(void *);   /**< Task wrapper entry point. */
    void *arg;                /**< Opaque argument passed to @ref entry. */
    void (*on_exit)(void *);  /**< Exit callback invoked with return value. */
    uint32_t saved_irq_depth; /**< Per-fiber `irq_depth` preserved across switches. */
} host_frame_t;

void host_x86_64_swap(void **from_rsp, void *to_rsp);
void host_x86_64_trampoline(void);
void host_x86_64_entry(void *raw);

static void           *boot_rsp;
#else
/**
 * @brief Per-task execution metadata stored at the aligned base of a host task stack buffer.
 */
typedef struct {
    ucontext_t context;      /**< Saved POSIX `ucontext_t` state for `swapcontext()`. */
    void *(*entry)(void *);  /**< Task wrapper entry point. */
    void *arg;               /**< Opaque argument passed to @ref entry. */
    void (*on_exit)(void *); /**< Exit callback invoked with @ref entry return value. */
    uint32_t saved_irq_depth;/**< Per-fiber `irq_depth` preserved across `swapcontext()`. */
} host_frame_t;

_Static_assert(offsetof(host_frame_t, context) == 0,
               "context must be first member of host_frame_t");

static ucontext_t      boot_context;
#endif
static struct timespec boot_time;
static uint32_t        irq_depth;

static tick_t          host_deadline_target;
static uint8_t         host_deadline_is_armed;
static uint8_t         host_fake_clock_on;
static tick_t          host_fake_now;
static uint8_t         host_pending_irq;
static void          (*host_idle_step_cb)(void);

static void host_read_monotonic(struct timespec *ts)
{
    clock_gettime(CLOCK_MONOTONIC, ts);
}

#if defined(__x86_64__) && !defined(__ILP32__)
void host_x86_64_entry(void *raw)
{
    host_frame_t *frame = (host_frame_t *)raw;
    irq_depth           = frame->saved_irq_depth;
    void         *ret   = frame->entry(frame->arg);
    if (frame->on_exit) {
        frame->on_exit(ret);
    }
}
#else
static void host_task_trampoline(uint32_t hi, uint32_t lo)
{
    uintptr_t     raw   = ((uintptr_t)hi << 32) | (uintptr_t)lo;
    host_frame_t *frame = (host_frame_t *)raw;
    irq_depth           = frame->saved_irq_depth;
    void         *ret   = frame->entry(frame->arg);
    if (frame->on_exit) {
        frame->on_exit(ret);
    }
}
#endif

void arch_host_fake_clock_enable(int enable)
{
    host_fake_clock_on     = enable ? 1u : 0u;
    host_fake_now          = (tick_t)0;
    host_deadline_is_armed = 0u;
    host_pending_irq       = 0u;
    host_idle_step_cb      = NULL;
}

void arch_host_fake_clock_set(tick_t ticks)
{
    host_fake_now = ticks;
}

void arch_host_fake_clock_advance(tick_t delta)
{
    host_fake_now = (tick_t)(host_fake_now + delta);
}

int arch_host_deadline_armed(tick_t *out)
{
    if (out && host_deadline_is_armed) {
        *out = host_deadline_target;
    }
    return (int)host_deadline_is_armed;
}

void arch_host_set_pending_irq(int pending)
{
    host_pending_irq = pending ? 1u : 0u;
}

void arch_host_set_idle_step_cb(void (*cb)(void))
{
    host_idle_step_cb = cb;
}

void arch_init(void)
{
    irq_depth              = 0u;
    host_deadline_is_armed = 0u;
    host_deadline_target   = (tick_t)0;
    host_pending_irq       = 0u;
    host_read_monotonic(&boot_time);
}

uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *))
{
    uintptr_t     aligned   = ((uintptr_t)stack_base + 15u) & ~(uintptr_t)15u;
    host_frame_t *frame     = (host_frame_t *)aligned;
    frame->entry            = entry;
    frame->arg              = arg;
    frame->on_exit          = on_exit;
    frame->saved_irq_depth  = 0u;

#if defined(__x86_64__) && !defined(__ILP32__)
    uintptr_t sp_top = ((uintptr_t)stack_base + stack_bytes) & ~(uintptr_t)15u;
    uint64_t *sp     = (uint64_t *)sp_top;
    *(--sp) = 0ULL;
    *(--sp) = (uint64_t)(uintptr_t)host_x86_64_trampoline;
    *(--sp) = 0ULL; /* rbp */
    *(--sp) = 0ULL; /* rbx */
    *(--sp) = (uint64_t)(uintptr_t)frame; /* r12 -> trampoline passes as rdi */
    *(--sp) = 0ULL; /* r13 */
    *(--sp) = 0ULL; /* r14 */
    *(--sp) = 0ULL; /* r15 */
    frame->rsp = (void *)sp;
    return (uint32_t *)frame;
#else
    size_t        pad       = (size_t)(aligned - (uintptr_t)stack_base);
    size_t        hdr_bytes = (sizeof(host_frame_t) + 15u) & ~(size_t)15u;

    getcontext(&frame->context);
    frame->context.uc_stack.ss_sp   = (uint8_t *)aligned + hdr_bytes;
    frame->context.uc_stack.ss_size = stack_bytes - pad - hdr_bytes;
    frame->context.uc_link          = NULL;

    uintptr_t ptr = (uintptr_t)frame;
    uint32_t  hi  = (uint32_t)(ptr >> 32);
    uint32_t  lo  = (uint32_t)(ptr & 0xFFFFFFFFu);
    makecontext(&frame->context, (void (*)(void))host_task_trampoline, 2, hi, lo);

    return (uint32_t *)&frame->context;
#endif
}

void arch_start_first_task(uint32_t *first_sp)
{
    host_frame_t *next = (host_frame_t *)first_sp;
    irq_depth          = next->saved_irq_depth;
#if defined(__x86_64__) && !defined(__ILP32__)
    host_x86_64_swap(&boot_rsp, next->rsp);
#else
    swapcontext(&boot_context, &next->context);
#endif
}

void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)
{
    host_frame_t *prev = (host_frame_t *)(*from_sp);
    host_frame_t *next = (host_frame_t *)to_sp;
    if (prev != next) {
        prev->saved_irq_depth = irq_depth;
        irq_depth             = next->saved_irq_depth;
#if defined(__x86_64__) && !defined(__ILP32__)
        host_x86_64_swap(&prev->rsp, next->rsp);
#else
        swapcontext(&prev->context, &next->context);
#endif
    }
}

_Noreturn void arch_stop_scheduler(void)
{
#if defined(__x86_64__) && !defined(__ILP32__)
    void *unused_rsp = NULL;
    host_x86_64_swap(&unused_rsp, boot_rsp);
#else
    setcontext(&boot_context);
#endif
    __builtin_unreachable();
}

void arch_yield(void)
{
}

uint32_t arch_irq_lock(void)
{
    uint32_t prev = irq_depth;
    irq_depth++;
    return prev;
}

void arch_irq_unlock(uint32_t key)
{
    KERNEL_ASSERT(irq_depth > 0u && key == irq_depth - 1u);
    irq_depth = key;
}

tick_t arch_counter_read(void)
{
    if (host_fake_clock_on) {
        return host_fake_now;
    }
    struct timespec now;
    host_read_monotonic(&now);
    int64_t sec  = (int64_t)now.tv_sec - (int64_t)boot_time.tv_sec;
    int64_t nsec = (int64_t)now.tv_nsec - (int64_t)boot_time.tv_nsec;
    if (sec < 0) {
        return (tick_t)0;
    }
    int64_t total_ns = sec * 1000000000LL + nsec;
    if (total_ns <= 0) {
        return (tick_t)0;
    }
#if TICKS_PER_US == 1ULL
    return (tick_t)((uint64_t)total_ns / 1000ULL);
#else
    return (tick_t)(((uint64_t)total_ns * TICKS_PER_US) / 1000ULL);
#endif
}

void arch_deadline_set(tick_t abs_tick)
{
    host_deadline_target   = abs_tick;
    host_deadline_is_armed = 1u;
}

void arch_deadline_disable(void)
{
    host_deadline_is_armed = 0u;
    host_deadline_target   = (tick_t)0;
}

int arch_deadline_pending(void)
{
    if (host_pending_irq) {
        host_pending_irq = 0u;
        return 1;
    }
    if (host_deadline_is_armed &&
        (stick_t)(arch_counter_read() - host_deadline_target) >= 0) {
        return 1;
    }
    return 0;
}

void arch_idle_wait(void)
{
    uint32_t saved_depth = irq_depth;
    irq_depth            = 0u;

    if (host_fake_clock_on) {
        if (host_idle_step_cb) {
            host_idle_step_cb();
        } else if (host_deadline_is_armed &&
                   (stick_t)(host_fake_now - host_deadline_target) < 0) {
            host_fake_now = host_deadline_target;
        }
        host_deadline_is_armed = 0u;
        irq_depth              = saved_depth;
        return;
    }

    uint64_t wait_ticks = 1000ULL; /* 1 ms fallback when no deadline armed */
    tick_t   now        = arch_counter_read();
    if (host_deadline_is_armed) {
        stick_t diff = (stick_t)(host_deadline_target - now);
        wait_ticks   = (diff > 0) ? (uint64_t)diff : 0ULL;
    }
    if (wait_ticks > 0ULL) {
        struct timespec req;
#if TICKS_PER_US == 1ULL
        uint64_t        ns_total = wait_ticks * 1000ULL;
#else
        uint64_t        ns_total = (wait_ticks * 1000ULL) / TICKS_PER_US;
#endif
        if (ns_total == 0ULL) {
            ns_total = 1000ULL;
        }
        req.tv_sec  = (time_t)(ns_total / 1000000000ULL);
        req.tv_nsec = (long)(ns_total % 1000000000ULL);
        (void)syscall(SYS_clock_nanosleep, CLOCK_MONOTONIC, 0, &req, NULL);
    }
    host_deadline_is_armed = 0u;
    irq_depth              = saved_depth;
}

__attribute__((weak)) uint32_t *arch_prepare_next_task(uint32_t *current_sp)
{
    return current_sp;
}

#if ENABLE_STACK_GUARD
#define STACK_GUARD_CANARY 0xA5A55A5Au

static uintptr_t host_stack_guard_addr(const void *stack_base)
{
    uintptr_t aligned   = ((uintptr_t)stack_base + 15u) & ~(uintptr_t)15u;
    size_t    hdr_bytes = (sizeof(host_frame_t) + 15u) & ~(size_t)15u;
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
