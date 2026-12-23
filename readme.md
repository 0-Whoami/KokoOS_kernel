# KokoOS Kernel

The KokoOS kernel is a fixed-memory, priority-preemptive tickless deadline scheduler with native task, synchronization (`mutex_t`, `cond_t`, `event_t`, `waitq_t`), monotonic time, and CPU architecture interfaces. It has zero dependency on POSIX, libc, filesystems, drivers, or parent OS headers (`make check-boundaries` enforces this).

It builds standalone via `kernel/Makefile` (`make -C kernel test`, `make -C kernel bench`) or as `libkernel.a` via `kernel/module.mk` in the parent firmware build.

## Architecture & Invariants

- **Priorities & Scheduling Profiles (`UNIQUE_PRIORITIES`):** Priority `0` is highest; user tasks use `0..MAX_PRIORITIES - 2`, and idle runs at `MAX_PRIORITIES - 1`. An $O(1)$ 32-bit ready bitmap selects the highest-priority runnable task. When `ENABLE_PI == 0`, `ENABLE_RR == 0`, `ENABLE_APP_SPAWN == 0`, and `ENABLE_DYN_TASK == 0`, `UNIQUE_PRIORITIES` defaults to `1` (**Profile S**: unique compile-time priorities, direct `task_t` placement in `.bss.tcbs.p00..p31`, and direct task handoff on preempting wake). Otherwise `UNIQUE_PRIORITIES == 0` (**Profile G**: 1-byte circular `sched_ready_tail[]` FIFO queues per priority, optional lazy 1-hop PI, and cooperative same-priority `task_yield()` rotation).
- **Contiguous `.bss.tcbs.*` Slot Model:** On host, `sched_idle_task` (`id == 0`, `TASK_NONE`) resides in `.bss.tcbs.0`; on ARMv7E-M, idle runs in Thread mode on MSP (`SCHED_IDLE_TOKEN = (task_t *)1u`, `EXC_RETURN = 0xFFFFFFF9`, resetting `MSP = _estack` across idle↔task transitions) so `.bss.tcbs.0` is empty. Static `TASK_DEFINE` / `ENTRY_DEFINE` TCBs reside in `SORT_BY_NAME(.bss.tcbs.p*)` (Profile S, with duplicate-priority links rejected via `prio_slot_NN` in `.discard.prio`) or `.bss.tcbs.1*` (Profile G), and optional pooled `dyn_tcbs[MAX_DYNAMIC_TASKS]` in `.bss.tcbs.2*`. Slots resolve via `__tcb_base` (`id - 1` bias when idle TCB is omitted) with zero `sched_slots[]` pointer indirection.
- **Packed `task_t`:** `task_t` (`kernel/include/kernel/task_layout.h`) puts `stack_ptr` at offset `0`, drops the stored `id` field, and feature-gates optional members (`stack_base`, `exit_value`, `held_mutexes`, `waitq`, `deadline`, `task_errno`, `priority`, `base_priority`, `next`, `timer_next`, `timer_prev`, `joiner`). Minimal 32-bit ARM Profile S `task_t` is `8 B` (`_Static_assert`).
- **Tickless Deadlines (`ENABLE_TIMERS`):** When enabled, monotonic `tick_t` wraps safely in 32-bit (`COUNTER_BITS=32`, default) or 64-bit (`COUNTER_BITS=64`) using constant-ratio `TICKS_PER_US = COUNTER_HZ / 1000000ULL`, avoiding 64-bit division helpers on Cortex-M4. When `ENABLE_TIMERS == 0`, `boards/*/src/timer.c` and deadline queue fields are omitted.
- **Wait Queues, Mutexes & Events:** `waitq_t` and `wait1_t` are `1 B` circular/single-waiter slots (`TASK_NONE == 0`). `wait1_empty()` is `static inline __attribute__((always_inline))` with UP compiler barriers when `ARCH_SMP == 0`. `mutex_t` is `2 B` without `ENABLE_PI` (`owner` + `wq` sharing one 16-bit halfword); on ARMv7E-M with `!ENABLE_RUNTIME_CHECKS`, inline `mutex_lock_fast()` (`LDREXB`/`STREXB`) and `mutex_unlock_fast()` (`LDREXH`/`STREXH`) handle uncontended paths without `BASEPRI` masking, tail-calling `__attribute__((noinline))` `mutex_lock_slow()` / `mutex_unlock_slow()` on contention. `event_t` (`ENABLE_EVENT`) blocks tasks on `waitq_t` (`event_wait_any`, `event_wait_all`) without `task_yield()` spinning.
- **Unified Status Codes:** Kernel and sync APIs return `EOK` (`0`) on success and `-Exxx` (`-EINVAL`, `-EBUSY`, `-EAGAIN`, `-EPERM`, `-ETIMEDOUT`, `-ENOSYS`, `-ENOENT`, `-EMFILE`, `-EBADF`) on error.

## Files & Modules (`kernel/module.mk`)

| Path | Role |
|---|---|
| `kernel/module.mk` | Component manifest listing `KERNEL_CORE_SRCS`, optional module sources, arch sources, and `KERNEL_KEYS` |
| `kernel/Makefile` | Standalone host unit-test/benchmark and cross-arch archive build (`tests/tcbs.ld`) |
| `kernel/include/kernel/arch.h` | CPU-portable architecture port contract (implemented by `kernel/arch/*`) |
| `kernel/include/kernel/board.h` | Kernel-called board hardware timer contract (implemented by `boards/*`) |
| `kernel/include/kernel/config.h` | Wrapper including generated `<config.h>` and `<kernel/config_check.h>` |
| `kernel/include/kernel/config_check.h` | Compile-time `_Static_assert` validation for all `CONFIG_KEYS` |
| `kernel/include/kernel/critical.h` | Public `critical_enter()` / `critical_exit()` interrupt-masking API |
| `kernel/include/kernel/debug.h` | Debug-only `KERNEL_ASSERT()` invariant macro |
| `kernel/include/kernel/event.h` | Kernel blocking 32-bit `event_t` API (`event_set`, `event_wait_any`, `event_wait_all`) |
| `kernel/include/kernel/sched.h` | Consolidated `sched_ctx`, idle/overflow hooks, `sched_prepare_next_task()`, and `sched_wait_*` APIs |
| `kernel/include/kernel/status.h` | Standard POSIX-aligned `EOK` (`0`) and `-Exxx` error codes (`#ifndef`-guarded) |
| `kernel/include/kernel/sync.h` | 2-byte `mutex_t` (with optional lazy 1-hop PI and ARM `LDREXB`/`LDREXH` fast paths) and 1-byte `cond_t` API (`ENABLE_SYNC`, `ENABLE_PI`, `ENABLE_CONDVAR`) |
| `kernel/include/kernel/task.h` | `TASK_DEFINE`, `TASK_STACK_DEFINE`, `task_create_static`, `task_create`, `task_exit`, `task_join`, `task_detach` |
| `kernel/include/kernel/task_layout.h` | Feature-gated packed `task_t` layout (`8 B` minimal Profile S ARM), `task_state_t`, `TASK_NONE` |
| `kernel/include/kernel/time.h` | `tick_t`, `time_counter_hz()`, `time_now()`, `time_elapsed_us()`, checked `task_sleep_us/ms`, `task_sleep_ticks`, `task_sleep_until` |
| `kernel/include/kernel/waitq.h` | 1-byte `waitq_t` and `wait1_t`, `always_inline` `wait1_empty()`, `waitq_wait_locked`, `wait1_wait_locked`, `waitq_wake_one`, `wait1_wake_one`, `waitq_wake_all` |
| `kernel/src/sched.c` | Core tickless priority scheduler, Profile S/G ready queues, direct handoff, `sched_cur_id`, wait queues, deadline queue, host `sched_idle_task` (`.bss.tcbs.0`) |
| `kernel/src/sched_priv.h` | Private scheduler declarations and `sched_ctz32()` shared across `kernel/src/*.c` |
| `kernel/src/event.c` | Kernel blocking `event_t` implementation (`ENABLE_EVENT`) |
| `kernel/src/sync.c` | Optional `mutex_t` (`noinline` slow paths, lazy 1-hop PI when `ENABLE_PI`) and `cond_t` (`ENABLE_CONDVAR`) |
| `kernel/src/dyn_task.c` | Optional zero-init `dyn_used_mask` and `.bss.tcbs.2` `dyn_tcbs[]` pool (`KERNEL_MODULES=dyn_task`) |
| `kernel/src/task_join.c` | Optional `task_join()` and `task_detach()` (`KERNEL_MODULES=join`) |
| `kernel/src/task_errno.c` | Optional per-task `task_errno_ptr()` (`KERNEL_MODULES=task_errno`) |
| `kernel/src/stack_guard.c` | Optional stack overflow canary notification (`KERNEL_MODULES=stack_guard`) |
| `kernel/arch/host/include/arch_inline.h` | Host port inline fast-path hook (empty; out-of-line in `arch.c`) |
| `kernel/arch/host/include/arch_hooks.h` | Deterministic fake-clock hooks for `kernel/tests/test_kernel.c` |
| `kernel/arch/host/src/arch.c` | Host fiber, `CLOCK_MONOTONIC`, and fake-clock HAL (`TARGET=host`) |
| `kernel/arch/host/src/context_x86_64.S` | Fast SysV AMD64 callee-save fiber context switch (`x86_64` host, with `ucontext_t` portable fallback) |
| `kernel/arch/arm/armv7em/src/arch.c` | ARMv7E-M HAL: `BASEPRI` lock, atomic `WFI`, FPU, MPU stack guard |
| `kernel/arch/arm/armv7em/src/context.S` | ARMv7E-M `arch_start_first_task` and single-base `sched_ctx` `PendSV_Handler` |
| `kernel/arch/arm/armv7em/include/arch_inline.h` | Inline `arch_irq_lock()`, `arch_irq_unlock()`, `arch_yield()`, `arch_switch_context()` |
| `kernel/arch/arm/armv6m/src/arch.c` | ARMv6-M HAL (Cortex-M0/M0+): `PRIMASK` lock, atomic `WFI`, software stack guard |
| `kernel/arch/arm/armv6m/src/context.S` | ARMv6-M Thumb-1 `arch_start_first_task` and single-base `sched_ctx` `PendSV_Handler` |
| `kernel/arch/arm/armv6m/include/arch_inline.h` | Inline `PRIMASK`-based `arch_irq_lock()`, `arch_irq_unlock()`, `arch_yield()`, `arch_switch_context()` |

## `CONFIG_KEYS`

`KERNEL_KEYS`: `TARGET_ARMV7EM`, `TARGET_ARMV6M`, `BUILD_DEBUG`, `ENABLE_RUNTIME_CHECKS`, `ENABLE_SYNC`, `ENABLE_DYN_TASK`, `MAX_DYNAMIC_TASKS`, `ENABLE_TASK_JOIN`, `ENABLE_TASK_ERRNO`, `ENABLE_STACK_GUARD`, `RR_SLICE_US`, `ENABLE_PI`, `ENABLE_RR`, `ENABLE_TIMERS`, `ENABLE_CONDVAR`, `ENABLE_EVENT`, `ENABLE_TASK_EXIT`, `UNIQUE_PRIORITIES`.

## Build and Test

```sh
make -C kernel test
make -C kernel test BUILD=release
make -C kernel test TOOLCHAIN=clang
make -C kernel bench
```
