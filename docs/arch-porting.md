# Architecture porting

An architecture port supplies the CPU operations that the scheduler cannot
implement independently. It creates initial task contexts, switches between
contexts, protects scheduler data, advances time, and waits while idle.

The interface is `include/arch.h`. The existing implementations are
`arch/host/arch.c` and `arch/arm/armv7em/`. A new port must implement the
same observable behavior, not merely provide matching function names.

## Port responsibilities

A port is responsible for:

- initializing the target timer and interrupt state;
- constructing a valid initial stack frame;
- launching the first task;
- saving and restoring task CPU state;
- locking and unlocking scheduler-critical sections;
- reporting monotonic ticks;
- entering a safe idle wait;
- stopping the scheduler;
- optionally enforcing stack guards or an MPU;
- optionally implementing hardware acceleration callbacks.

The scheduler supplies the task lifecycle and queue policy. The architecture
backend supplies execution-state mechanics and hardware-specific ordering.

## Required interface

`include/arch.h` declares:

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
uint32_t arch_tick_now(void);
_Noreturn void arch_stop_scheduler(void);
void arch_idle_sleep(uint32_t ticks);
uint32_t *arch_prepare_next_task(uint32_t *current_sp);
```

The ARM backend provides switch, yield, IRQ lock, unlock, and tick functions
as inline definitions in `arch/arm/armv7em/arch_inline.h`. The host backend
implements the corresponding functions in `arch/host/arch.c`.

### `arch_init()`

This function runs from `sched_init()` before task creation. It must establish
the timer, interrupt priority, and critical-section state needed by the
scheduler.

The ARM implementation:

- sets PendSV and SysTick to the lowest exception priority;
- configures SysTick for `CPU_HZ / TICK_HZ` periods;
- enables the SysTick interrupt and counter;
- enables full access to floating-point coprocessors when `HAS_FPU`;
- enables lazy floating-point stacking;
- enables MemManage and the MPU when `HAS_MPU`.

The host implementation resets its IRQ nesting depth and records the
`CLOCK_MONOTONIC` boot timestamp.

### `arch_stack_init()`

The function receives the lowest address and byte size of a task stack. It
must create a context that, when restored, invokes:

```text
entry(arg)
```

and passes the return value to `on_exit`.

The stack must remain valid for the task's entire lifetime. The scheduler
does not copy or free it. The caller is responsible for static or pooled
storage.

The ARM implementation aligns the top to eight bytes and writes:

- xPSR with the Thumb state bit set;
- halfword-aligned entry address in PC (the low Thumb bit is clear in the
  exception frame; xPSR supplies the execution state);
- `sched_task_exit()` in LR;
- zeroed R12, R3, R2, R1;
- argument in R0;
- an `EXC_RETURN` value when FPU support is enabled;
- zeroed R11-R4.

The host implementation places `host_frame_t` at the aligned lower edge of
the stack. It stores `ucontext_t`, entry, argument, and exit callback, sets the
fiber stack to the remaining bytes, and calls `makecontext()` with the
trampoline.

The minimum user stack is 512 bytes. The stack alignment is 16 bytes unless
`HAS_MPU` is enabled, in which case it is 32 bytes. The ARM initial frame also
requires an eight-byte-aligned top.

### `arch_start_first_task()`

This function enters the context returned by `arch_stack_init()`.

On ARM, it:

1. restores R4-R11 and optional LR;
2. sets PSP to the resulting stack pointer;
3. sets CONTROL to use PSP in Thread mode;
4. clears BASEPRI;
5. enables interrupts;
6. restores the hardware frame, restores the function pointer's Thumb bit, and
   branches to entry.

On host, it swaps from `boot_context` into the first fiber. The call returns
only after `arch_stop_scheduler()` restores the boot context.

### Context switching

The scheduler calls `arch_switch_context()` on the host and `arch_yield()` on
ARM. A port must preserve the scheduler's state ownership:

- the outgoing task's saved stack pointer must be written before control
  leaves it;
- the incoming task's saved pointer must be restored exactly;
- the scheduler's current-task pointer must match the executing context;
- interrupt-lock state must be restored in the correct nesting order;
- no switch may occur while the architecture lock is not held.

The ARM implementation saves R4-R11 and optional FPU registers to PSP, then
defers the switch to PendSV. `PendSV_Handler`:

1. saves the previous BASEPRI;
2. raises BASEPRI to `KERNEL_IRQ_PRIO`;
3. saves the outgoing software and optional FPU state;
4. calls `arch_prepare_next_task()` when guard or MPU support is enabled;
5. otherwise updates `sched_current_task` and consumes
   `sched_pending_next_task`;
6. restores the incoming state and PSP;
7. restores BASEPRI and returns.

If a tick arrives while a PendSV switch is pending, `sched_tick_isr()` can
replace the pending target if a higher-priority task becomes ready.

### Interrupt locking

`arch_irq_lock()` returns an opaque key that the matching
`arch_irq_unlock()` restores. Calls may nest. The key must preserve the prior
interrupt state, not merely indicate that interrupts are currently disabled.

ARM uses BASEPRI. `KERNEL_IRQ_PRIO` must be in the range `0x10` through
`0xE0` and aligned to 16. This mask blocks scheduler-related interrupts at or
below the threshold while leaving higher-priority zero-latency interrupts
unmasked.

The host implementation increments `irq_depth`. It does not mask POSIX
signals; host scheduling is cooperative through `swapcontext()`, and the
kernel test environment does not use asynchronous preemption.

### Timing and idle

`arch_tick_now()` returns a 32-bit monotonic tick count. ARM reads
`sched_tick_count`; host converts `CLOCK_MONOTONIC` elapsed nanoseconds into
ticks.

`arch_idle_sleep(ticks)` is called only by the idle task with interrupts
unlocked. ARM executes `wfi`. Host calls `clock_nanosleep()` for the requested
tick interval, clamped to at least one tick.

The tick source must be consistent with `TICK_HZ`. ARM configures SysTick
using `CPU_HZ / TICK_HZ`. A port that uses a different timer must provide the
same monotonic wrap behavior and invoke `sched_tick_isr()` at the configured
rate.

### Scheduler stop

`arch_stop_scheduler()` is `Noreturn`.

ARM enters an infinite `wfi` loop. Host restores `boot_context`, which returns
control to `sched_start()` and eventually to `os_boot()` or the test caller.

## Optional stack protection

When `ENABLE_STACK_GUARD` is enabled, the port implements:

```c
void arch_stack_guard_init(void *stack_base, size_t stack_bytes);
int arch_stack_guard_check(const void *stack_base,
                           const uint32_t *stack_ptr);
```

The guard is initialized after `arch_stack_init()` so the initial frame does
not overwrite the canary. The scheduler checks it before a switch. A failed
check invokes the weak `sched_on_stack_overflow()` hook.

ARM places a `0xA5A55A5A` canary at the aligned stack base and verifies that
the saved stack pointer is above the guard. Host places the canary immediately
after `host_frame_t`.

When `HAS_MPU` and `TARGET_ARMV7EM` are enabled, the port also implements
`arch_mpu_set_stack_guard()`. ARM region 7 is configured as a 32-byte
no-access region at the aligned stack base. The MPU is enabled in
`arch_init()`, and a MemManage fault calls `sched_on_stack_overflow()` before
halting.

The MPU option is incompatible with `TARGET_HOST`.

## Porting constraints

- `MAX_TASKS` is between 2 and 254; `0xFF` is reserved.
- `MAX_PRIORITIES` is between 2 and 32.
- User stacks are at least 512 bytes.
- `TASK_STACK_ALIGN` is 16 bytes without MPU and 32 bytes with MPU.
- `KERNEL_IRQ_PRIO` must be 16-byte aligned and within its valid range.
- The architecture must preserve ABI alignment for the initial frame.
- The architecture must not allocate task storage or call the OS layer.
- The architecture must not make `sched_tick_count` non-monotonic except for
  the documented 32-bit wrap.
- `arch_irq_lock()` and `arch_irq_unlock()` must support nested calls.

## Hardware acceleration

The optional acceleration interface is declared in `include/accel.h`.

| Flag | Required symbol | Fallback |
|---|---|---|
| `HAS_CRC` | `arch_accel_crc32()` | Software CRC-32 selected by `CRC32_FAST` |
| `HAS_DMA` | `arch_accel_copy()` | `__builtin_memcpy` |
| `HAS_DSP && TARGET_ARMV7EM` | Inline ARM `smlad` | Scalar signed dot product |

Hardware callbacks are compile-time selections, not runtime plug-ins. A board
that enables `HAS_CRC` or `HAS_DMA` must provide the corresponding symbol.
The current ARM board enables `HAS_DSP` and uses the inline instruction path.

## Verification checklist

A new architecture port should verify:

1. A task entry receives the correct argument and exits through
   `sched_task_exit()`.
2. A higher-priority task preempts the current task.
3. Equal-priority round-robin behavior matches `SCHED_RR_TICKS`.
4. IRQ locks nest and restore the prior state.
5. Sleep deadlines survive 32-bit tick wrap.
6. A joinable task retains its exit value until join.
7. A mutex waiter wakes and rechecks ownership.
8. Stack guards detect overwrite.
9. The idle task stops or waits correctly.
10. The selected timer rate matches `TICK_HZ`.

**Previous:** [Scheduler and synchronization](./scheduler-and-sync.md) |
**Next:** [Parent architecture guide](https://github.com/0-Whoami/KokoOS/blob/master/docs/internals/Architecture.md)
