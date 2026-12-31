/**
 * @file kernel/arch/arm/armv7r/src/arch.c
 * @brief ARMv7-R (Cortex-R5F) architecture HAL: deferred yield state, VFPv3-D16 init, System-mode idle, and stack guard.
 */

#include "../../../../src/sched_priv.h"
#include <kernel/arch.h>
#include <kernel/board.h>

/** @brief Non-zero when a context switch is deferred until leaving the outermost IRQ lock or ISR. */
volatile uint32_t arch_yield_pending;
/** @brief Active IRQ handler nesting depth (`0` in System mode task/idle context). */
volatile uint32_t arch_irq_nest;

void arch_init(void)
{
    arch_yield_pending = 0u;
    arch_irq_nest      = 0u;

#if HAS_FPU
    uint32_t cpacr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 2" : "=r"(cpacr));
    cpacr |= (0xFu << 20); /* Enable full access to CP10 and CP11 */
    __asm__ volatile(
        "mcr p15, 0, %0, c1, c0, 2\n"
        "isb\n"
        "mov r1, #0x40000000\n"
        "vmsr fpexc, r1\n"
        :
        : "r"(cpacr)
        : "r1", "memory");
#endif

    board_timer_init();
}

uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *))
{
    uintptr_t top = ((uintptr_t)stack_base + stack_bytes) & ~(uintptr_t)(ARCH_EXC_STACK_ALIGN - 1u);
    uint32_t *sp  = (uint32_t *)top;
    uint32_t addr = (uint32_t)(uintptr_t)entry;

    /* Hardware-compatible rfeia frame at the top of the stack (highest addresses). */
    sp[-1] = (addr & 1u) ? 0x3Fu : 0x1Fu;   /* SPSR: SYS mode, IRQ enabled, T bit from entry */
    sp[-2] = addr & ~(uint32_t)1u;          /* PC */
#if ENABLE_TASK_EXIT
    sp[-3] = (uint32_t)(uintptr_t)on_exit;  /* LR */
#else
    (void)on_exit;
#endif
    sp[-16] = (uint32_t)(uintptr_t)arg;     /* r0 */

#if HAS_FPU
    /* Reserve 34 words below r0 for d0-d15 (32), fpscr (1), and alignment pad (1). */
    return sp - 50;
#else
    return sp - 16;
#endif
}

[[noreturn]] void arch_stop_scheduler(void)
{
    __asm__ volatile("cpsid i" ::: "memory");
    for (;;) {
        __asm__ volatile("wfi");
    }
}

[[noreturn]] void arch_idle_loop(void)
{
    for (;;) {
        if (sched_ready_mask == 0u) {
            sched_idle_enter_hook();
        }
#if ENABLE_TIMERS
        uint32_t key = arch_irq_lock();
        sched_idle_sync_locked();
        arch_irq_unlock(key);
#endif
        __asm__ volatile("cpsid i\n" ::: "memory");
        if (!sched_has_ready_or_pending_irq()) {
            __asm__ volatile("dsb\nwfi\nisb\n" ::: "memory");
        }
        __asm__ volatile("cpsie i\n" ::: "memory");
        sched_idle_exit_hook();
        if (sched_ready_mask != 0u) {
            uint32_t rkey = arch_irq_lock();
            sched_reschedule_locked();
            arch_irq_unlock(rkey);
        }
    }
}

#if ENABLE_STACK_GUARD
#define STACK_GUARD_CANARY 0xA5A55A5Au

static uintptr_t arm_stack_guard_addr(const void *stack_base)
{
    return ((uintptr_t)stack_base + 3u) & ~(uintptr_t)3u;
}

void arch_stack_guard_init(void *stack_base, size_t stack_bytes)
{
    (void)stack_bytes;
    *(volatile uint32_t *)arm_stack_guard_addr(stack_base) = STACK_GUARD_CANARY;
}

int arch_stack_guard_check(const void *stack_base, const uint32_t *stack_ptr)
{
    uintptr_t guard = arm_stack_guard_addr(stack_base);
    return (uintptr_t)stack_ptr > guard &&
           *(const volatile uint32_t *)guard == STACK_GUARD_CANARY;
}
#endif
