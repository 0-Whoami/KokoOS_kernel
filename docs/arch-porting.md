# Architecture Porting Guide

To support a new CPU architecture under `kernel/arch/<name>/`, implement the interface declared in `kernel/include/arch.h`. The scheduler never accesses CPU registers directly.

---

## 1. Required `include/arch.h` Functions

| Function | Signature | Contract |
|----------|-----------|----------|
| `arch_init` | `void arch_init(void)` | Configure system tick timer (`TICK_HZ`) and interrupt priorities. |
| `arch_stack_init` | `uint32_t *arch_stack_init(void *stack_base, size_t stack_bytes, void (*entry)(void *), void *arg, void (*on_exit)(void))` | Build an initial stack frame at the top of the stack returning into `entry(arg)` with link register set to `on_exit`. Return initial `stack_ptr`. |
| `arch_start_first_task` | `void arch_start_first_task(uint32_t *first_sp)` | Load `first_sp` and start executing the first task. |
| `arch_switch_context` | `void arch_switch_context(uint32_t **from_sp, uint32_t *to_sp)` | Save outgoing context to `*from_sp` and switch to `to_sp` (or pend PendSV). |
| `arch_yield` | `void arch_yield(void)` | Trigger a synchronous or deferred reschedule. |
| `arch_prepare_next_task` | `uint32_t *arch_prepare_next_task(uint32_t *current_sp)` | Weak default overridden by `sched.c`; saves `current_sp` and returns next task's `stack_ptr`. |
| `arch_irq_lock` | `uint32_t arch_irq_lock(void)` | Disable preemptive interrupts/signals and return the previous state key. |
| `arch_irq_unlock` | `void arch_irq_unlock(uint32_t key)` | Restore interrupt/signal state from `key`. |
| `arch_idle_sleep` | `void arch_idle_sleep(uint32_t ticks)` | Enter low-power sleep for up to `ticks` ticks. |
| `arch_tick_now` | `uint32_t arch_tick_now(void)` | Return monotonic tick count. |
| `arch_stop_scheduler` | `_Noreturn void arch_stop_scheduler(void)` | Host-only: return to boot context when no user tasks remain. |

---

## 2. Existing Backends & Stack Sizing

- **`arch/host/arch.c`**: Linux host simulation using `<ucontext.h>` and monotonic clock syscalls (no hardware required; powers `make test` and `make run`).
- **`arch/arm/armv7em/arch.c` + `context.S`**: Cortex-M4/M7 backend using SysTick, PendSV, and conditional FPU register stacking (`#if HAS_FPU`).
- **Stack invariants**: User stacks must be at least `512` bytes (`DEFAULT_STACK_SIZE >= 512`), and the dedicated idle stack (`IDLE_STACK_SIZE >= 256`, default `8192` on `TARGET_HOST` for `<ucontext.h>` / signal frames, `512` on bare-metal) is allocated separately from `default_stacks[][]`.
