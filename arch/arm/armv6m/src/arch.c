/**
 * @file kernel/arch/arm/armv6m/src/arch.c
 * @brief ARMv6-M architecture HAL: PendSV, PRIMASK, Thread-mode MSP idle, and stack guard.
 */

#include "../../../../src/sched_priv.h"
#include <kernel/arch.h>
#if ENABLE_TIMERS
#include <kernel/board.h>
#endif

#define SCB_SHPR3_ADDR 0xE000ED20u

void arch_init(void)
{
    volatile uint32_t *shpr3 = (volatile uint32_t *)SCB_SHPR3_ADDR;
    /* Lowest priority for PendSV (byte 2 of SHPR3). */
    *shpr3 |= 0x00C00000u;

#if ENABLE_TIMERS
    board_timer_init();
#endif
}

uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *))
{
    uintptr_t top = ((uintptr_t)stack_base + stack_bytes) & ~(uintptr_t)(ARCH_EXC_STACK_ALIGN - 1u);
    uint32_t *sp  = (uint32_t *)top;

    /* Only write non-zero words; static stacks are zeroed in .bss and fresh
     * AAPCS entry functions do not read r1-r3, r12, or r4-r11 on entry. */
    sp[-1] = 0x01000000u;                                   /* xPSR: Thumb */
    sp[-2] = (uint32_t)((uintptr_t)entry & ~(uintptr_t)1u); /* PC */
#if ENABLE_TASK_EXIT
    sp[-3] = (uint32_t)(uintptr_t)on_exit;                  /* LR */
#else
    (void)on_exit;
#endif
    sp[-8] = (uint32_t)(uintptr_t)arg;                      /* r0 */

    return sp - 16;
}

_Noreturn void arch_stop_scheduler(void)
{
    for (;;) {
        __asm__ volatile("wfi");
    }
}

_Noreturn void arch_idle_loop(void)
{
    for (;;) {
#if ENABLE_HOOKS
        if (sched_ready_mask == 0u) {
            sched_idle_enter_hook();
        }
#endif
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
#if ENABLE_HOOKS
        sched_idle_exit_hook();
#endif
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
