#include "arch.h"
#include "config_defaults.h"

#define SCB_ICSR_ADDR 0xE000ED04u
#define SCB_SHPR3_ADDR 0xE000ED20u
#define SYST_CSR_ADDR 0xE000E010u
#define SYST_RVR_ADDR 0xE000E014u
#define SYST_CVR_ADDR 0xE000E018u

#define PENDSVSET_BIT (1u << 28)

#ifndef CPU_HZ
#define CPU_HZ 25000000u
#endif

static volatile uint32_t arm_ticks;

void sched_tick_isr(void);

void arch_init(void)
{
    volatile uint32_t *shpr3 = (volatile uint32_t *)SCB_SHPR3_ADDR;
    volatile uint32_t *rvr = (volatile uint32_t *)SYST_RVR_ADDR;
    volatile uint32_t *cvr = (volatile uint32_t *)SYST_CVR_ADDR;
    volatile uint32_t *csr = (volatile uint32_t *)SYST_CSR_ADDR;

    arm_ticks = 0;
    *shpr3 |= 0xFFFF0000u; /* Lowest priority for PendSV and SysTick */
    *rvr = (CPU_HZ / (uint32_t)TICK_HZ) - 1u;
    *cvr = 0u;
    *csr = 0x07u; /* CLKSOURCE | TICKINT | ENABLE */
}

uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void (*entry)(void *), void *arg,
                          void (*on_exit)(void))
{
    uintptr_t top = ((uintptr_t)stack_base + stack_bytes) & ~(uintptr_t)7u;
    uint32_t *sp = (uint32_t *)top;

    /* Hardware exception frame (popped on EXC_RETURN) */
    *(--sp) = 0x01000000u; /* xPSR: Thumb bit set */
    *(--sp) = (uint32_t)(uintptr_t)entry;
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

void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)
{
    (void)from_sp;
    (void)to_sp;
    *(volatile uint32_t *)SCB_ICSR_ADDR = PENDSVSET_BIT;
}

_Noreturn void arch_stop_scheduler(void)
{
    for (;;)
    {
        __asm__ volatile("wfi");
    }
}

void arch_yield(void)
{
    *(volatile uint32_t *)SCB_ICSR_ADDR = PENDSVSET_BIT;
}

uint32_t arch_irq_lock(void)
{
    uint32_t primask;
    __asm__ volatile("mrs %0, primask\ncpsid i" : "=r"(primask)::"memory");
    return primask;
}

void arch_irq_unlock(uint32_t key)
{
    __asm__ volatile("msr primask, %0" ::"r"(key) : "memory");
}

void arch_idle_sleep(uint32_t ticks)
{
    (void)ticks;
    __asm__ volatile("wfi");
}

uint32_t arch_tick_now(void)
{
    return arm_ticks;
}

void SysTick_Handler(void)
{
    arm_ticks++;
    sched_tick_isr();
}

__attribute__((weak)) uint32_t *arch_prepare_next_task(uint32_t *current_sp)
{
    return current_sp;
}
