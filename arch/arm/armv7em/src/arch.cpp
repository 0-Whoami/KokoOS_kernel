/**
 * @file kernel/arch/arm/armv7em/src/arch.c
 * @brief ARMv7E-M architecture HAL: PendSV, BASEPRI, Thread-mode MSP idle, MPU, and FPU.
 */

#include "../../../../src/sched_priv.h"
#include <kernel/arch.h>
#include <kernel/board.h>

#if HAS_MPU
/** @brief Cortex-M MemoryManagement fault handler for MPU stack-guard violation. */
extern "C" void MemManage_Handler(void);
#endif

#define SCB_SHPR3_ADDR 0xE000ED20u
#define SCB_SHCSR_ADDR 0xE000ED24u
#define SCB_CPACR_ADDR 0xE000ED88u
#define MPU_CTRL_ADDR  0xE000ED94u
#define MPU_RBAR_ADDR  0xE000ED9Cu
#define MPU_RASR_ADDR  0xE000EDA0u
#define FPU_FPCCR_ADDR 0xE000EF34u

void arch_init(void)
{
    volatile uint32_t *shpr3 = (volatile uint32_t *)SCB_SHPR3_ADDR;
    /* Lowest priority for PendSV. */
    *shpr3 = *shpr3 | 0x00FF0000u;

    board_timer_init();

#if HAS_FPU
    volatile uint32_t *cpacr = (volatile uint32_t *)SCB_CPACR_ADDR;
    volatile uint32_t *fpccr = (volatile uint32_t *)FPU_FPCCR_ADDR;
    *cpacr = *cpacr | (0xFu << 20);
    *fpccr = *fpccr | 0xC0000000u;
    __asm__ volatile("dsb\nisb" ::: "memory");
#endif

#if HAS_MPU
    volatile uint32_t *shcsr = (volatile uint32_t *)SCB_SHCSR_ADDR;
    *shcsr = *shcsr | (1u << 16);
    *(volatile uint32_t *)MPU_CTRL_ADDR   = 0x5u;
    __asm__ volatile("dsb\nisb" ::: "memory");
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

#if HAS_FPU
    sp[-9] = 0xFFFFFFFDu;                                   /* EXC_RETURN */
    return sp - 17;
#else
    return sp - 16;
#endif
}

[[noreturn]] void arch_stop_scheduler(void)
{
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

#if HAS_MPU
extern "C" void MemManage_Handler(void)
{
#if ENABLE_STACK_GUARD
    sched_overflow_notify(sched_ctx.current);
#endif
    arch_stop_scheduler();
}
#endif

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

#if HAS_MPU
void arch_mpu_set_stack_guard(const void *stack_base)
{
    uintptr_t addr = ((uintptr_t)stack_base + 31u) & ~(uintptr_t)31u;
    *(volatile uint32_t *)MPU_RBAR_ADDR = (uint32_t)(addr | (1u << 4) | 7u);
    *(volatile uint32_t *)MPU_RASR_ADDR = (4u << 1) | 1u;
    __asm__ volatile("dsb\nisb" ::: "memory");
}
#endif
