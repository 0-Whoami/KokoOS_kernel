# Architecture porting

An architecture port implements `kernel/include/arch.h` for a target CPU ISA,
and embedded boards supply the hardware monotonic counter and one-shot compare
callbacks (`board_timer_*`) when running in default tickless mode.

Existing ports live in `kernel/arch/host/arch.c` (with test hooks in
`kernel/arch/host/host_test_hooks.h`) and `kernel/arch/arm/armv7em/` (`arch.c`,
`arch_inline.h`, `context.S`).

## Required interface (`kernel/include/arch.h`)

```c
void arch_init(void);
uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *));
void arch_start_first_task(uint32_t *first_sp);
void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp);
void arch_yield(void);
uint32_t arch_irq_lock(void);
void arch_irq_unlock(uint32_t key);
uint64_t arch_counter_read(void);
void arch_deadline_set(uint64_t abs_tick);
void arch_deadline_disable(void);
int arch_deadline_pending(void);
void arch_idle_wait(void);
_Noreturn void arch_stop_scheduler(void);
uint32_t *arch_prepare_next_task(uint32_t *current_sp);
```

## Timer and atomic idle contract

1. `arch_counter_read()` returns a monotonic 64-bit count in `COUNTER_HZ` units.
2. `arch_deadline_set(abs_tick)` programs a one-shot interrupt for `abs_tick`.
   If `abs_tick <= arch_counter_read()`, the port arranges an immediate pending
   wakeup rather than wrapping around a full counter period.
3. `arch_deadline_disable()` masks/disarms the one-shot compare interrupt when
   no sleep, timed wait, or round-robin peer deadline is active.
4. `arch_idle_wait()` is called with `arch_irq_lock()` held and must atomically
   unmask interrupts and wait (on ARMv7E-M: `cpsid i`, `BASEPRI = 0`, verify
   `!arch_deadline_pending()`, `dsb; wfi`, restore `BASEPRI = KERNEL_IRQ_PRIO`,
   `cpsie i; isb`) so wakeups arriving just before sleep are never lost.

On `armv7em_qemu`, `boards/armv7em_qemu/timer.c` implements `board_timer_init()`,
`board_counter_read()`, `board_deadline_set()`, `board_deadline_disable()`, and
`board_deadline_pending()` on the MPS2-AN386 CMSDK Dual-Timer (`DualTimer_Handler`).
SysTick is only used when `ENABLE_PERIODIC_TICK=1` (`kernel/modules/periodic_tick.c`).
