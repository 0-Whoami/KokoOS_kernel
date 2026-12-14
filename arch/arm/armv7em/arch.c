/**
 * @file kernel/arch/arm/armv7em/arch.c
 * @brief ARMv7E-M (Cortex-M4/M7) architecture HAL: SysTick, PendSV, BASEPRI, MPU, and stack framing.
 */

#include "arch.h"
#include "config_defaults.h"
#if HAS_MPU && ENABLE_STACK_GUARD
#include "sched.h"
#endif

/** @brief System Control Block System Handler Priority Register 3 address (PendSV and SysTick). */
#define SCB_SHPR3_ADDR 0xE000ED20u
/** @brief System Control Block System Handler Control and State Register address. */
#define SCB_SHCSR_ADDR 0xE000ED24u
/** @brief System Control Block Coprocessor Access Control Register address (CP10/CP11). */
#define SCB_CPACR_ADDR 0xE000ED88u
/** @brief MPU Control Register address. */
#define MPU_CTRL_ADDR  0xE000ED94u
/** @brief MPU Region Base Address Register address. */
#define MPU_RBAR_ADDR  0xE000ED9Cu
/** @brief MPU Region Attribute and Size Register address. */
#define MPU_RASR_ADDR  0xE000EDA0u
/** @brief Floating-Point Context Control Register address (`ASPEN` / `LSPEN`). */
#define FPU_FPCCR_ADDR 0xE000EF34u
/** @brief SysTick Control and Status Register address. */
#define SYST_CSR_ADDR  0xE000E010u
/** @brief SysTick Reload Value Register address. */
#define SYST_RVR_ADDR  0xE000E014u
/** @brief SysTick Current Value Register address. */
#define SYST_CVR_ADDR  0xE000E018u

#ifndef CPU_HZ
/** @brief Default core clock frequency in Hz when not specified by the board configuration. */
#define CPU_HZ 25000000u
#endif

/* Kernel tick hook defined in kernel/src/sched.c. */
void sched_tick_isr(void);

void arch_init(void)
{
    volatile uint32_t *shpr3 = (volatile uint32_t *)SCB_SHPR3_ADDR;
    volatile uint32_t *rvr = (volatile uint32_t *)SYST_RVR_ADDR;
    volatile uint32_t *cvr = (volatile uint32_t *)SYST_CVR_ADDR;
    volatile uint32_t *csr = (volatile uint32_t *)SYST_CSR_ADDR;

    *shpr3 |= (0xFF000000u | 0x00FF0000u); /* Lowest priority for PendSV and SysTick */
    *rvr = (CPU_HZ / (uint32_t)TICK_HZ) - 1u;
    *cvr = 0u;
    *csr = 0x07u; /* CLKSOURCE | TICKINT | ENABLE */

#if HAS_FPU
    *(volatile uint32_t *)SCB_CPACR_ADDR |= (0xFu << 20); /* CP10/CP11 full access */
    *(volatile uint32_t *)FPU_FPCCR_ADDR |= 0xC0000000u; /* ASPEN | LSPEN lazy stacking */
    __asm__ volatile("dsb\nisb" ::: "memory");
#endif

#if HAS_MPU
    *(volatile uint32_t *)SCB_SHCSR_ADDR |= (1u << 16); /* MEMFAULTENA */
    *(volatile uint32_t *)MPU_CTRL_ADDR = 0x5u;         /* PRIVDEFENA | ENABLE */
    __asm__ volatile("dsb\nisb" ::: "memory");
#endif
}

uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *))
{
    /* Enforce AAPCS 8-byte stack alignment at initial top-of-stack. */
    uintptr_t top = ((uintptr_t)stack_base + stack_bytes) & ~(uintptr_t)7u;
    uint32_t *sp = (uint32_t *)top;

    /* Hardware exception frame (popped on EXC_RETURN) */
    *(--sp) = 0x01000000u; /* xPSR: Thumb bit set */
    *(--sp) = (uint32_t)((uintptr_t)entry & ~(uintptr_t)1u); /* PC is halfword-aligned */
    *(--sp) = (uint32_t)(uintptr_t)on_exit;
    *(--sp) = 0u;                       /* R12 */
    *(--sp) = 0u;                       /* R3 */
    *(--sp) = 0u;                       /* R2 */
    *(--sp) = 0u;                       /* R1 */
    *(--sp) = (uint32_t)(uintptr_t)arg; /* R0 */

#if HAS_FPU
    *(--sp) = 0xFFFFFFFDu; /* EXC_RETURN slot (popped as LR in {r4-r11, lr}) */
#endif

    /* Software-saved registers (R11..R4) */
    for (int i = 0; i < 8; i++)
    {
        *(--sp) = 0u;
    }

    return sp;
}

_Noreturn void arch_stop_scheduler(void)
{
    for (;;)
    {
        __asm__ volatile("wfi");
    }
}

#if HAS_MPU
/**
 * @brief Cortex-M MemManage fault handler invoked on MPU stack-guard violations.
 *
 * Overrides the startup weak handler when `HAS_MPU != 0`. Notifies
 * sched_on_stack_overflow() when `ENABLE_STACK_GUARD != 0`, then halts via
 * arch_stop_scheduler().
 */
void MemManage_Handler(void)
{
#if ENABLE_STACK_GUARD
    sched_on_stack_overflow(sched_current_task);
#endif
    arch_stop_scheduler();
}
#endif

void arch_idle_sleep(uint32_t ticks)
{
    (void)ticks;
    __asm__ volatile("wfi");
}

/**
 * @brief Cortex-M SysTick interrupt handler advancing the OS tick counter and scheduler.
 * @note Runs in Handler mode; notifies sched_tick_isr() to advance the OS tick counter.
 */
void SysTick_Handler(void)
{
    sched_tick_isr();
}

__attribute__((weak)) uint32_t *arch_prepare_next_task(uint32_t *current_sp)
{
    return current_sp;
}

#if ENABLE_STACK_GUARD
/** @brief Magic canary word placed at the bottom of each ARM task stack. */
#define STACK_GUARD_CANARY 0xA5A55A5Au

/**
 * @brief Computes the 32-bit aligned guard canary address at @p stack_base.
 * @param stack_base Lowest address of the allocated stack buffer.
 * @return Aligned address for the 4-byte canary word.
 */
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
