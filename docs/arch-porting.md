# Architecture Porting

## Mental model

A CPU port teaches the [kernel](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#kernel) how to start a [task](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#task), pause it, and resume it.

The CPU-specific code is an [architecture backend](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#architecture-backend). It also protects shared scheduler data during a [critical section](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#critical-section) and lets the processor wait when there is no work.

The interface is declared in `include/arch.h`. The [ARMv7E-M](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#armv7e-m) inline functions are in `arch/arm/armv7em/arch_inline.h`; the host implementation is in `arch/host/arch.c`. A new [architecture backend](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#architecture-backend) must preserve the contracts below. The parent KokoOS [architecture chapter](https://github.com/0-Whoami/KokoOS/blob/master/docs/internals/Architecture.md) covers system boot and the OS-to-kernel boundary; this guide focuses on the CPU interface.

## Walkthrough

1. `arch_init()` configures the target's timer and [interrupt](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#irq) state.
2. `arch_stack_init()` builds the first saved context on the supplied task stack.
3. `arch_start_first_task()` launches the first task. Later, the [context switch](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#context-switch) saves the outgoing task and restores the selected task.
4. `arch_irq_lock()` and `arch_irq_unlock()` protect scheduler data while it is being changed.
5. The timer advances kernel [ticks](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#tick). The [idle task](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#idle-task) calls `arch_idle_sleep()` when no user task is ready.
6. Optional hooks add a [stack guard](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#stack-guard) or an [MPU](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#mpu) guard when their compile-time settings are enabled.

## Exact specification

The public signatures are in `include/arch.h`. ARMv7E-M implements `arch_switch_context()`, `arch_yield()`, `arch_irq_lock()`, `arch_irq_unlock()`, and `arch_tick_now()` as inline functions. Other backends provide the declared functions in their architecture source.

<details>
<summary>Required functions and target-specific behavior</summary>

### Public signatures

These declarations are from `include/arch.h`. ARMv7E-M supplies the `TARGET_ARMV7EM` functions through `arch_inline.h`.

```c
void arch_init(void);
uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes,
                          void *(*entry)(void *), void *arg,
                          void (*on_exit)(void *));
void arch_start_first_task(uint32_t *first_sp);

#if !TARGET_ARMV7EM
void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp);
void arch_yield(void);
uint32_t arch_irq_lock(void);
void arch_irq_unlock(uint32_t key);
uint32_t arch_tick_now(void);
#endif

_Noreturn void arch_stop_scheduler(void);
void arch_idle_sleep(uint32_t ticks);
uint32_t *arch_prepare_next_task(uint32_t *current_sp);

#if ENABLE_STACK_GUARD
void arch_stack_guard_init(void *stack_base, size_t stack_bytes);
int arch_stack_guard_check(const void *stack_base, const uint32_t *stack_ptr);
#endif

#if HAS_MPU && TARGET_ARMV7EM
void arch_mpu_set_stack_guard(const void *stack_base);
#endif
```

### Required interface

| Function | Contract |
|---|---|
| `arch_init()` | Configure the target timer for `TICK_HZ` and the interrupt state needed by the scheduler. ARMv7E-M configures [SysTick](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#systick), PendSV, interrupt priorities, and optional FPU/MPU state. |
| `arch_stack_init(base, bytes, entry, arg, on_exit)` | Build an initial task context in the supplied stack and return its saved pointer. The context must call `entry(arg)` and pass the return value to `on_exit`. |
| `arch_start_first_task(first_sp)` | Start the initial context returned by `arch_stack_init()`. |
| `arch_switch_context(from_sp, to_sp)` | Save the outgoing [stack pointer](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#stack-pointer) through `from_sp` and switch to `to_sp`, or defer the switch to an exception. ARMv7E-M pends [PendSV](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#pendsv) instead of switching inline. |
| `arch_yield()` | Request a reschedule. ARMv7E-M sets `SCB_ICSR.PENDSVSET`; the host backend does not need a separate yield operation. |
| `arch_irq_lock()` / `arch_irq_unlock(key)` | Mask the target's preemptive scheduler [IRQs](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#irq) and restore the prior state from `key`. ARMv7E-M raises and restores [BASEPRI](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#basepri) using `KERNEL_IRQ_PRIO`. |
| `arch_idle_sleep(ticks)` | Let the idle task wait for an interrupt or timer event. ARMv7E-M executes `wfi`; the host sleeps for the requested tick interval, clamped to at least one tick. |
| `arch_tick_now()` | Return the monotonic tick count since `arch_init()`, modulo `2^32`. ARMv7E-M reads `sched_tick_count`; host derives ticks from `CLOCK_MONOTONIC`. |
| `arch_stop_scheduler()` | Stop scheduling. The host restores the boot context; ARMv7E-M does not return and waits with `wfi`. |

`arch_prepare_next_task(current_sp)` has a weak architecture default that returns `current_sp`. `src/sched.c` provides the scheduler implementation: it saves the outgoing stack pointer, commits `sched_pending_next_task`, performs enabled stack checks or MPU updates, and returns the incoming stack pointer. ARMv7E-M calls it from `PendSV_Handler` when `HAS_MPU || ENABLE_STACK_GUARD`.

### Optional protection functions

| Function | Compile-time gate | Contract |
|---|---|---|
| `arch_stack_guard_init(base, bytes)` | `ENABLE_STACK_GUARD` | Write the `0xA5A55A5Au` canary at the target's stack-guard location after `arch_stack_init()` has built the initial context. |
| `arch_stack_guard_check(base, sp)` | `ENABLE_STACK_GUARD` | Return non-zero when the canary is intact and, on ARM, the stack pointer remains above the guard. |
| `arch_mpu_set_stack_guard(base)` | `HAS_MPU && TARGET_ARMV7EM` | Align the base upward to 32 bytes and set MPU region 7 as a 32-byte no-access guard. |

### Stack and interrupt requirements

- User stacks are at least `512` bytes. `DEFAULT_STACK_SIZE` is statically constrained to at least `512`; `IDLE_STACK_SIZE` is at least `256`.
- `TASK_STACK_ALIGN` is `16` bytes when `HAS_MPU == 0` and `32` bytes when `HAS_MPU != 0`. A caller-supplied stack must be 32-byte aligned when the MPU option is enabled.
- ARMv7E-M `arch_stack_init()` aligns the initial top of stack to 8 bytes and creates the hardware [exception frame](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#exception-frame) plus the software-saved `R4-R11` frame. When the [FPU](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#fpu) option is enabled, it includes the `EXC_RETURN` slot; PendSV saves and restores `S16-S31` for an active floating-point context.
- `KERNEL_IRQ_PRIO` is constrained to `0x10..0xE0` and must be 16-byte aligned. ARM `arch_irq_lock()` raises `BASEPRI` to this threshold, leaving higher-priority interrupts unmasked.
- `HAS_MPU` requires `TARGET_ARMV7EM` and is not supported on `TARGET_HOST`.

### Existing backends

- `arch/host/arch.c` uses [POSIX](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#posix) `ucontext` task contexts and `CLOCK_MONOTONIC` time. It switches synchronously and returns to the saved boot context when the scheduler stops.
- `arch/arm/armv7em/arch.c`, `arch_inline.h`, and `context.S` implement SysTick, PendSV, `BASEPRI` locking, the initial exception frame, and optional FPU and MPU handling.

</details>
