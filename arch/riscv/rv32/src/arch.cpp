/**
 * @file kernel/arch/riscv/rv32/src/arch.c
 * @brief RISC-V (RV32 M-mode) architecture HAL: mtvec setup, deferred yield state, idle loop, and stack guard.
 */

#include "../../../../src/sched_priv.h"
#include <kernel/arch.h>
#include <kernel/board.h>

/** @brief Trap entry vector implemented in `context.S`. */
extern void trap_entry(void);

/** @brief Non-zero when a context switch is deferred until leaving the outermost IRQ lock or trap. */
volatile uint32_t arch_yield_pending;
/** @brief Active interrupt trap nesting depth (`0` in task or idle context). */
volatile uint32_t arch_irq_nest;

/** @brief Initial `mstatus` for new tasks: MPP=M-mode (3 << 11) | MPIE=1 (1 << 7). */
#define RISCV_MSTATUS_TASK_INIT 0x00001880u
/** @brief Machine timer interrupt enable bit (`MTIE`, bit 7) in `mie`. */
#define RISCV_MIE_MTIE          (1u << 7)

void arch_init(void)
{
    arch_yield_pending = 0u;
    arch_irq_nest      = 0u;

    /* Install direct-mode trap handler in mtvec (4-byte aligned). */
    uintptr_t vec = (uintptr_t)&trap_entry;
    __asm__ volatile("csrw mtvec, %0" :: "r"(vec) : "memory");

    board_timer_init();
#if ENABLE_TIMERS
    __asm__ volatile("csrs mie, %0" :: "r"(RISCV_MIE_MTIE) : "memory");
#endif
}

uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *))
{
    uintptr_t top = ((uintptr_t)stack_base + stack_bytes) & ~(uintptr_t)(ARCH_EXC_STACK_ALIGN - 1u);
    uint32_t *sp  = (uint32_t *)top - 32; /* 128-byte aligned frame */

    sp[0] = (uint32_t)(uintptr_t)entry;     /* mepc */
    sp[1] = RISCV_MSTATUS_TASK_INIT;        /* mstatus: MPP=M, MPIE=1 */
#if ENABLE_TASK_EXIT
    sp[2] = (uint32_t)(uintptr_t)on_exit;   /* ra */
#else
    (void)on_exit;
    sp[2] = 0u;
#endif
    sp[8] = (uint32_t)(uintptr_t)arg;       /* a0 */

    return sp;
}

[[noreturn]] void arch_stop_scheduler(void)
{
    __asm__ volatile("csrci mstatus, 8" ::: "memory");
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
        __asm__ volatile("csrci mstatus, 8\n" ::: "memory");
        if (!sched_has_ready_or_pending_irq()) {
            __asm__ volatile("wfi\n" ::: "memory");
        }
        __asm__ volatile("csrsi mstatus, 8\n" ::: "memory");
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

static uintptr_t rv_stack_guard_addr(const void *stack_base)
{
    return ((uintptr_t)stack_base + 3u) & ~(uintptr_t)3u;
}

void arch_stack_guard_init(void *stack_base, size_t stack_bytes)
{
    (void)stack_bytes;
    *(volatile uint32_t *)rv_stack_guard_addr(stack_base) = STACK_GUARD_CANARY;
}

int arch_stack_guard_check(const void *stack_base, const uint32_t *stack_ptr)
{
    uintptr_t guard = rv_stack_guard_addr(stack_base);
    return (uintptr_t)stack_ptr > guard &&
           *(const volatile uint32_t *)guard == STACK_GUARD_CANARY;
}
#endif
