# KokoOS Kernel

The KokoOS kernel is a fixed-memory, priority-preemptive tickless deadline scheduler with native task, synchronization (`mutex_t`, `cond_t`, `event_t`, `waitq_t`), monotonic time, and CPU architecture interfaces. It has zero dependency on POSIX, libc, filesystems, drivers, or parent OS headers (`make check-boundaries` enforces this).

It builds standalone via `kernel/Makefile` (`make -C kernel test`, `make -C kernel bench`) or as `libkernel.a` via `kernel/module.mk` in the parent firmware build.

## Architecture & Invariants

- **Priorities & Scheduling:** Priority `0` is highest; user tasks use `0..MAX_PRIORITIES - 2`, and idle runs at `MAX_PRIORITIES - 1`. An $O(1)$ 32-bit ready bitmap selects the highest-priority runnable task. Per-priority circular `sched_ready_tail[]` FIFO queues provide ready and wait behavior; equal-priority tasks rotate on a fixed 1 ms slice when timers are enabled. Optional lazy 1-hop priority inheritance is used by `ENABLE_PI`.
- **Contiguous `.bss.tcbs.*` Slot Model:** On host, `sched_idle_task` (`id == 0`, `TASK_NONE`) resides in `.bss.tcbs.0`; on ARMv7E-M, idle runs in Thread mode on MSP (`SCHED_IDLE_TOKEN = (task_t *)1u`, `EXC_RETURN = 0xFFFFFFF9`, resetting `MSP = _estack` across idle↔task transitions) so `.bss.tcbs.0` is empty. Static `TASK_DEFINE` / `ENTRY_DEFINE` TCBs reside in `.bss.tcbs.1*`, and optional pooled `dyn_tcbs[MAX_DYNAMIC_TASKS]` in `.bss.tcbs.2*`. Slots resolve via `__tcb_base` (`id - 1` bias when idle TCB is omitted) with zero `sched_slots[]` pointer indirection.
- **Scheduler Port Boundary:** `sched.c` uses the compile-time private interface selected through the kernel source include path: `src/ports/host/sched_port.h` or `src/ports/embedded/sched_port.h`. These headers inline TCB mapping, idle representation, and switch mechanics; the selected `sched_port_host.c` or `sched_port_embedded.c` supplies lifecycle and idle services. The common scheduler has no `TARGET_HOST` branches, and port selection does not add runtime dispatch.
- **Packed `task_t`:** `task_t` (`kernel/include/kernel/task_layout.h`) puts `stack_ptr` at offset `0`, drops the stored `id` field, and feature-gates optional members (`stack_base`, `exit_value`, `held_mutexes`, `waitq`, `deadline`, `task_errno`, `priority`, `base_priority`, `next`, `timer_next`, `timer_prev`, `joiner`).
- **Tickless Deadlines (`ENABLE_TIMERS`):** When enabled, monotonic `tick_t` wraps safely in 32-bit (`COUNTER_BITS=32`, default) or 64-bit (`COUNTER_BITS=64`) using constant-ratio `TICKS_PER_US = COUNTER_HZ / 1000000ULL`, avoiding 64-bit division helpers on Cortex-M4. When `ENABLE_TIMERS == 0`, `boards/*/src/timer.c` and deadline queue fields are omitted.
- **Wait Queues, Mutexes & Events:** `waitq_t` and `wait1_t` are `1 B` circular/single-waiter slots (`TASK_NONE == 0`). `wait1_empty()` is `static inline __attribute__((always_inline))` with UP compiler barriers when `ARCH_SMP == 0`. `mutex_t` is `2 B` without `ENABLE_PI` (`owner` + `wq` sharing one 16-bit halfword); on ARMv7E-M with `!ENABLE_RUNTIME_CHECKS`, inline `mutex_lock_fast()` (`LDREXB`/`STREXB`) and `mutex_unlock_fast()` (`LDREXH`/`STREXH`) handle uncontended paths without `BASEPRI` masking, tail-calling `__attribute__((noinline))` `mutex_lock_slow()` / `mutex_unlock_slow()` on contention. `event_t` (`ENABLE_EVENT`) blocks tasks on `waitq_t` (`event_wait_any`, `event_wait_all`) without `task_yield()` spinning.
- **Unified Status Codes:** Kernel and sync APIs return `EOK` (`0`) on success and `-Exxx` (`-EINVAL`, `-EBUSY`, `-EAGAIN`, `-EPERM`, `-ETIMEDOUT`, `-ENOSYS`, `-ENOENT`, `-EMFILE`, `-EBADF`) on error.

## Files & Modules (`kernel/module.mk`)

| Path | Role |
|---|---|
| `kernel/module.mk` | Component manifest listing `KERNEL_CORE_SRCS`, optional module sources, arch sources, and `KERNEL_KEYS` |
| `kernel/Makefile` | Standalone host unit-test/benchmark and cross-arch archive build (`tests/tcbs.ld`) |
| `kernel/include/kernel/arch.h` | CPU-portable architecture port contract (implemented by `kernel/arch/*`) |
| `kernel/include/kernel/board.h` | Kernel-called board timer contract and host clock/wait contract (implemented by `boards/*`) |
| `kernel/include/kernel/config.h` | Wrapper including generated `<config.h>` and `<kernel/config_check.h>` |
| `kernel/include/kernel/config_check.h` | Compile-time `_Static_assert` validation for all `CONFIG_KEYS` |
| `kernel/include/kernel/critical.h` | Public `critical_enter()` / `critical_exit()` interrupt-masking API |
| `kernel/include/kernel/debug.h` | Debug-only `KERNEL_ASSERT()` invariant macro |
| `kernel/include/kernel/event.h` | Kernel blocking 32-bit `event_t` API (`event_set`, `event_wait_any`, `event_wait_all`) |
| `kernel/include/kernel/sched.h` | Consolidated `sched_ctx`, idle/overflow hooks, `sched_prepare_next_task()`, and `sched_wait_*` APIs |
| `kernel/include/kernel/status.h` | Standard POSIX-aligned `EOK` (`0`) and `-Exxx` error codes (`#ifndef`-guarded) |
| `kernel/include/kernel/sync.h` | 2-byte `mutex_t` (with optional lazy 1-hop PI and ARM `LDREXB`/`LDREXH` fast paths) and 1-byte `cond_t` API (`ENABLE_SYNC`, `ENABLE_PI`, `ENABLE_CONDVAR`) |
| `kernel/include/kernel/task.h` | `TASK_DEFINE`, `TASK_STACK_DEFINE`, `task_create_static`, `task_create`, `task_exit`, `task_join`, `task_detach` |
| `kernel/include/kernel/task_layout.h` | Feature-gated packed `task_t` layout, `task_state_t`, `TASK_NONE` |
| `kernel/include/kernel/time.h` | `tick_t`, `time_counter_hz()`, `time_now()`, `time_elapsed_us()`, checked `task_sleep_us/ms`, `task_sleep_ticks`, `task_sleep_until` |
| `kernel/include/kernel/waitq.h` | 1-byte `waitq_t` and `wait1_t`, `always_inline` `wait1_empty()`, `waitq_wait_locked`, `wait1_wait_locked`, `waitq_wake_one`, `wait1_wake_one`, `waitq_wake_all` |
| `kernel/src/sched.cpppp` | Core tickless priority scheduler, ready queues, wait queues, deadline queue, and scheduler lifecycle |
| `kernel/src/sched_priv.h` | Private scheduler declarations and `sched_ctz32()` shared across `kernel/src/*.c` |
| `kernel/src/ports/host/sched_port.h` | Inlined host TCB mapping, idle-fiber representation, and synchronous context-switch mechanics |
| `kernel/src/ports/embedded/sched_port.h` | Inlined embedded TCB mapping, idle-token representation, and deferred context-switch mechanics |
| `kernel/src/sched_port_host.cpppp` | Host idle-fiber TCB/stack and scheduler lifecycle services |
| `kernel/src/sched_port_embedded.cpppp` | Embedded idle-loop and scheduler lifecycle services |
| `kernel/src/event.cpppp` | Kernel blocking `event_t` implementation (`ENABLE_EVENT`) |
| `kernel/src/sync.cpppp` | Optional `mutex_t` (`noinline` slow paths, lazy 1-hop PI when `ENABLE_PI`) and `cond_t` (`ENABLE_CONDVAR`) |
| `kernel/src/dyn_task.cpppp` | Optional zero-init `dyn_used_mask` and `.bss.tcbs.2` `dyn_tcbs[]` pool (`KERNEL_MODULES=dyn_task`) |
| `kernel/src/task_join.cpppp` | Optional `task_join()` and `task_detach()` (`KERNEL_MODULES=join`) |
| `kernel/src/task_errno.cpppp` | Optional per-task `task_errno_ptr()` (`KERNEL_MODULES=task_errno`) |
| `kernel/src/stack_guard.cpppp` | Optional stack overflow canary notification (`KERNEL_MODULES=stack_guard`) |
| `kernel/arch/host/include/arch_inline.h` | Host port inline fast-path hook (empty; out-of-line in `arch.c`) |
| `kernel/arch/host/include/arch_hooks.h` | Deterministic fake-clock hooks for `kernel/tests/test_kernel.c` |
| `kernel/arch/host/src/arch.cpppp` | Host scheduler architecture adapter, contexts, deadlines, and fake-clock hooks (`TARGET=host`) |
| `kernel/arch/host/src/context_x86_64.S` | Optional fast SysV AMD64 callee-save context switch (`HOST_FAST_CONTEXT=1`) |
| `kernel/arch/host/src/context_win64.S` | Microsoft x64 ABI callee-save context switch for Windows host builds |
| `kernel/arch/arm/armv7em/src/arch.cpppp` | ARMv7E-M HAL: `BASEPRI` lock, atomic `WFI`, FPU, MPU stack guard |
| `kernel/arch/arm/armv7em/src/context.S` | ARMv7E-M `arch_start_first_task` and single-base `sched_ctx` `PendSV_Handler` |
| `kernel/arch/arm/armv7em/include/arch_inline.h` | Inline `arch_irq_lock()`, `arch_irq_unlock()`, `arch_yield()`, `arch_switch_context()` |
| `kernel/arch/arm/armv6m/src/arch.cpppp` | ARMv6-M HAL (Cortex-M0/M0+): `PRIMASK` lock, atomic `WFI`, software stack guard |
| `kernel/arch/arm/armv6m/src/context.S` | ARMv6-M Thumb-1 `arch_start_first_task` and single-base `sched_ctx` `PendSV_Handler` |
| `kernel/arch/arm/armv6m/include/arch_inline.h` | Inline `PRIMASK`-based `arch_irq_lock()`, `arch_irq_unlock()`, `arch_yield()`, `arch_switch_context()` |
| `kernel/arch/arm/armv7r/src/arch.cpppp` | ARMv7-R (Cortex-R5F) HAL: deferred yield state, VFPv3-D16 init, System-mode idle, software stack guard |
| `kernel/arch/arm/armv7r/src/context.S` | ARMv7-R `arch_start_first_task`, `arch_dispatch_yield`, `SVC_Handler`, and nested `IRQ_Handler` |
| `kernel/arch/arm/armv7r/include/arch_inline.h` | Inline `CPSR`-based `arch_irq_lock()`, deferred-SVC `arch_irq_unlock()`, `arch_yield()`, `arch_switch_context()` |
| `kernel/arch/riscv/rv32/src/arch.cpppp` | RISC-V (RV32 M-mode) HAL: `mtvec` setup, deferred yield state, idle loop, software stack guard |
| `kernel/arch/riscv/rv32/src/context.S` | RISC-V RV32 `arch_start_first_task` and direct-mode `trap_entry` (`ecall` yield + IRQ dispatch) |
| `kernel/arch/riscv/rv32/include/arch_inline.h` | Inline `mstatus.MIE` lock, deferred-`ecall` `arch_irq_unlock()`, `arch_yield()`, `arch_switch_context()` |

## `CONFIG_KEYS`

`KERNEL_KEYS`: `TARGET_ARMV7EM`, `TARGET_ARMV6M`, `TARGET_ARMV7R`, `TARGET_RISCV`, `BUILD_DEBUG`, `ENABLE_RUNTIME_CHECKS`, `ENABLE_SYNC`, `ENABLE_DYN_TASK`, `MAX_DYNAMIC_TASKS`, `ENABLE_TASK_JOIN`, `ENABLE_TASK_ERRNO`, `ENABLE_STACK_GUARD`, `ENABLE_PI`, `ENABLE_TIMERS`, `ENABLE_CONDVAR`, `ENABLE_EVENT`, `ENABLE_TASK_EXIT`, `HOST_PLATFORM_WINDOWS`, `HOST_FAST_CONTEXT`.

## Build and Test

```sh
make -C kernel test
make -C kernel test BUILD=release
make -C kernel test TOOLCHAIN=clang
make -C kernel bench
```
