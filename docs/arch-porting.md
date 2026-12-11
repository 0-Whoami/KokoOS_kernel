# Architecture Porting Guide

To support a new CPU architecture under `kernel/arch/<name>/`, implement the interface declared in `kernel/include/arch.h`. The scheduler never accesses CPU registers directly.

---

## 1. Required `include/arch.h` Functions

| Function | Signature | Contract |
|----------|-----------|----------|
| `arch_init` | `void arch_init(void)` | Configure system tick timer (`TICK_HZ`), interrupt priorities, enable FPU CP10/CP11 + lazy stacking (`HAS_FPU=1`), and enable `MEMFAULTENA` + `MPU_CTRL` (`HAS_MPU=1`). |
| `arch_stack_init` | `uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes, void *(*entry)(void *), void *arg, void (*on_exit)(void *))` | Build an initial execution frame invoking `entry(arg)` and passing its return value to `on_exit`. Return initial `stack_ptr`. |
| `arch_start_first_task` | `void arch_start_first_task(uint32_t *first_sp)` | Load `first_sp` and start executing the first task. |
| `arch_switch_context` | `void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)` | Save outgoing context to `*from_sp` and switch to `to_sp` (or pend PendSV). |
| `arch_yield` | `void arch_yield(void)` | Trigger a synchronous or deferred reschedule. |
| `arch_prepare_next_task` | `uint32_t *arch_prepare_next_task(uint32_t *current_sp)` | Weak default overridden by `sched.c`; invoked by `PendSV_Handler` when `HAS_MPU \|\| ENABLE_STACK_GUARD` to save `current_sp`, commit `sched_pending_next_task`, run MPU/stack-guard checks, and return next task's `stack_ptr`. |
| `arch_irq_lock` | `uint32_t arch_irq_lock(void)` | Mask preemptive interrupts/signals (on ARMv7E-M, raises `BASEPRI` to `KERNEL_IRQ_PRIO`) and return the previous state key. |
| `arch_irq_unlock` | `void arch_irq_unlock(uint32_t key)` | Restore interrupt/signal state (`BASEPRI` on ARMv7E-M) from `key`. |
| `arch_idle_sleep` | `void arch_idle_sleep(uint32_t ticks)` | Enter low-power sleep for up to `ticks` ticks. |
| `arch_tick_now` | `uint32_t arch_tick_now(void)` | Return monotonic tick count. |
| `arch_stop_scheduler` | `_Noreturn void arch_stop_scheduler(void)` | Host-only: return to boot context when no user tasks remain (`wfi` loop on ARM). |
| `arch_stack_guard_init` | `void arch_stack_guard_init(void *stack_base, size_t stack_bytes)` | (`#if ENABLE_STACK_GUARD`) Write `0xA5A55A5Au` canary at the stack guard location. |
| `arch_stack_guard_check` | `int arch_stack_guard_check(const void *stack_base, const uint32_t *stack_ptr)` | (`#if ENABLE_STACK_GUARD`) Return non-zero if the canary (and `stack_ptr > guard` on ARM) is intact. |
| `arch_mpu_set_stack_guard` | `void arch_mpu_set_stack_guard(const void *stack_base)` | (`#if HAS_MPU && TARGET_ARMV7EM`) Align `stack_base` up to 32 bytes and program MPU region 7 as a 32-byte No-Access guard. |

---

## 2. Existing Backends & Stack Sizing

- **`arch/host/arch.c`**: Linux host simulation using `<ucontext.h>` and vDSO `clock_gettime(CLOCK_MONOTONIC, ...)` (no hardware required; powers `make test` and `make run`), plus `0xA5A55A5Au` canary support above `host_frame_t` when `ENABLE_STACK_GUARD=1`.
- **`arch/arm/armv7em/arch.c` + `arch_inline.h` + `context.S`**: Cortex-M4/M7 backend using SysTick (sharing `sched_tick_count`), PendSV, `static inline` `BASEPRI` (`KERNEL_IRQ_PRIO`) masking and `arch_yield()`/`arch_tick_now()` via `arch_inline.h`, conditional FPU register stacking (`#if HAS_FPU`), inline `PendSV_Handler` `sched_current_task` / `sched_pending_next_task` swap when `!(HAS_MPU || ENABLE_STACK_GUARD)` (calling `arch_prepare_next_task()` when enabled), `0xA5A55A5Au` stack canary checks (`ENABLE_STACK_GUARD=1`), and MPU region-7 32-byte No-Access stack guard (`HAS_MPU=1`, invoking `MemManage_Handler` on violation).
- **Stack invariants**: User stacks must be at least `512` bytes (`DEFAULT_STACK_SIZE >= 512`), and the dedicated idle stack (`IDLE_STACK_SIZE >= 256`, default `8192` on `TARGET_HOST` for `<ucontext.h>` / signal frames, `512` on bare-metal) is allocated separately from `default_stacks[][]`. Both `idle_stack` and `default_stacks[][]` align to `TASK_STACK_ALIGN` (`32` bytes when `HAS_MPU=1`, else `16` bytes).
