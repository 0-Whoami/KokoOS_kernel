# Architecture Porting Guide

To add a new CPU architecture under `kernel/arch/<name>/`, implement all functions declared in `include/arch.h`:

- `arch_init()` — Initialize system tick timer and interrupt priorities.
- `arch_stack_init()` — Construct an initial stack frame returning into `entry(arg)` with `on_exit` as link target.
- `arch_start_first_task()` — Restore the first task's context and begin execution.
- `arch_switch_context()` / `arch_yield()` / `arch_prepare_next_task()` — Save outgoing stack pointer and return incoming `stack_ptr`.
- `arch_irq_lock()` / `arch_irq_unlock()` — Save and restore interrupt mask state.
- `arch_idle_sleep()` / `arch_tick_now()` — Low-power idle wait (`wfi`) and monotonic tick counter.

## Existing Backends

- `arch/host/arch.c`: Cooperative/tickless Linux host simulation using `<ucontext.h>` and monotonic clock syscalls (zero external hardware required).
- `arch/arm/armv7em/arch.c` + `context.S`: Cortex-M4/M7 PendSV + SysTick + conditional FPU (`HAS_FPU`).
