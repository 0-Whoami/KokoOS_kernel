/**
 * @file kernel/arch/arm/armv7em/arch.c
 * @brief ARMv7E-M architecture HAL: PendSV, BASEPRI, atomic idle, MPU, FPU, and timer delegation.
 */

#include "arch.h"
#include "../../../src/sched_internal.h"

/** @brief Cortex-M SysTick vector handler. */
void SysTick_Handler(void);
#if HAS_MPU
/** @brief Cortex-M MemoryManagement fault handler for MPU stack-guard violation. */
void MemManage_Handler(void);
#endif

#define SCB_SHPR3_ADDR 0xE000ED20u
#define SCB_SHCSR_ADDR 0xE000ED24u
#define SCB_CPACR_ADDR 0xE000ED88u
#define MPU_CTRL_ADDR  0xE000ED94u
#define MPU_RBAR_ADDR  0xE000ED9Cu
#define MPU_RASR_ADDR  0xE000EDA0u
#define FPU_FPCCR_ADDR 0xE000EF34u
#define SYST_CSR_ADDR  0xE000E010u
#define SYST_RVR_ADDR  0xE000E014u
#define SYST_CVR_ADDR  0xE000E018u

#ifndef CPU_HZ
#define CPU_HZ 25000000u
#endif

#if ENABLE_PERIODIC_TICK
static volatile uint64_t arm_periodic_ticks;
#endif

void arch_init(void)
{
    volatile uint32_t *shpr3 = (volatile uint32_t *)SCB_SHPR3_ADDR;
    /* Lowest priority for PendSV and SysTick. */
    *shpr3 |= (0xFF000000u | 0x00FF0000u);

#if ENABLE_PERIODIC_TICK
    arm_periodic_ticks     = 0ULL;
    volatile uint32_t *rvr = (volatile uint32_t *)SYST_RVR_ADDR;
    volatile uint32_t *cvr = (volatile uint32_t *)SYST_CVR_ADDR;
    volatile uint32_t *csr = (volatile uint32_t *)SYST_CSR_ADDR;
    *rvr = (CPU_HZ / (uint32_t)TICK_HZ) - 1u;
    *cvr = 0u;
    *csr = 0x07u; /* CLKSOURCE | TICKINT | ENABLE */
#else
    board_timer_init();
#endif

#if HAS_FPU
    *(volatile uint32_t *)SCB_CPACR_ADDR |= (0xFu << 20);
    *(volatile uint32_t *)FPU_FPCCR_ADDR |= 0xC0000000u;
    __asm__ volatile("dsb\nisb" ::: "memory");
#endif

#if HAS_MPU
    *(volatile uint32_t *)SCB_SHCSR_ADDR |= (1u << 16);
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

    *(--sp) = 0x01000000u;                                  /* xPSR: Thumb */
    *(--sp) = (uint32_t)((uintptr_t)entry & ~(uintptr_t)1u);
    *(--sp) = (uint32_t)(uintptr_t)on_exit;
    *(--sp) = 0u;
    *(--sp) = 0u;
    *(--sp) = 0u;
    *(--sp) = 0u;
    *(--sp) = (uint32_t)(uintptr_t)arg;

#if HAS_FPU
    *(--sp) = 0xFFFFFFFDu;
#endif
    for (int i = 0; i < 8; i++) {
        *(--sp) = 0u;
    }
    return sp;
}

_Noreturn void arch_stop_scheduler(void)
{
    for (;;) {
        __asm__ volatile("wfi");
    }
}

uint64_t arch_counter_read(void)
{
#if ENABLE_PERIODIC_TICK
    uint32_t key = arch_irq_lock();
    uint64_t t   = arm_periodic_ticks;
    arch_irq_unlock(key);
    return t;
#else
    return board_counter_read();
#endif
}

void arch_deadline_set(uint64_t abs_tick)
{
#if ENABLE_PERIODIC_TICK
    (void)abs_tick;
#else
    board_deadline_set(abs_tick);
#endif
}

void arch_deadline_disable(void)
{
#if !ENABLE_PERIODIC_TICK
    board_deadline_disable();
#endif
}

int arch_deadline_pending(void)
{
#if ENABLE_PERIODIC_TICK
    return 0;
#else
    return board_deadline_pending();
#endif
}

void arch_idle_wait(void)
{
    /*
     * Atomic idle entry: hold PRIMASK=1 while dropping BASEPRI=0 so any IRQ
     * arriving before WFI prevents sleep (WFI exits immediately on pending IRQ
     * even under PRIMASK=1), then restore BASEPRI and re-enable PRIMASK.
     */
    __asm__ volatile(
        "cpsid i\n"
        "movs r0, #0\n"
        "msr basepri, r0\n"
        "dsb\n"
        "isb\n"
        ::: "r0", "memory");
    if (!arch_deadline_pending()) {
        __asm__ volatile("wfi" ::: "memory");
    }
    __asm__ volatile(
        "msr basepri, %0\n"
        "cpsie i\n"
        "isb\n"
        :: "r"((uint32_t)KERNEL_IRQ_PRIO)
        : "memory");
}

#if ENABLE_PERIODIC_TICK
void SysTick_Handler(void)
{
    uint32_t key = arch_irq_lock();
    arm_periodic_ticks++;
    arch_irq_unlock(key);
    sched_tick_isr();
}
#else
void SysTick_Handler(void)
{
}
#endif

#if HAS_MPU
void MemManage_Handler(void)
{
#if ENABLE_STACK_GUARD
    sched_overflow_notify(sched_current_task);
#endif
    arch_stop_scheduler();
}
#endif

__attribute__((weak)) uint32_t *arch_prepare_next_task(uint32_t *current_sp)
{
    return current_sp;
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

#if HAS_MPU
void arch_mpu_set_stack_guard(const void *stack_base)
{
    uintptr_t addr = ((uintptr_t)stack_base + 31u) & ~(uintptr_t)31u;
    *(volatile uint32_t *)MPU_RBAR_ADDR = (uint32_t)(addr | (1u << 4) | 7u);
    *(volatile uint32_t *)MPU_RASR_ADDR = (4u << 1) | 1u;
    __asm__ volatile("dsb\nisb" ::: "memory");
}
#endif
