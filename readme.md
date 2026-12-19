# KokoOS Kernel

The KokoOS kernel is a fixed-memory, priority-preemptive tickless deadline scheduler with native task, synchronization (`mutex_t`, `cond_t`, `event_t`, `waitq_t`), monotonic time, and CPU architecture interfaces. It has zero dependency on POSIX, libc, filesystems, drivers, or parent OS headers (`make check-boundaries` enforces this).

It builds standalone via `kernel/Makefile` (`make -C kernel test`, `make -C kernel bench`) or as `libkernel.a` via `kernel/module.mk` in the parent firmware build.

## Architecture & Invariants

- **Priorities:** Priority `0` is highest; user tasks use `0..MAX_PRIORITIES - 2`, and the idle task permanently runs at `MAX_PRIORITIES - 1`. An $O(1)$ 32-bit ready bitmap selects the highest-priority runnable task.
- **Contiguous `.bss.tcbs.*` Slot Model:** `sched_idle_task` (`id == 0`, `TASK_NONE`) resides in `.bss.tcbs.0`, static `TASK_DEFINE` / `ENTRY_DEFINE` TCBs in `.bss.tcbs.1`, and optional pooled `dyn_tcbs[MAX_DYNAMIC_TASKS]` in `.bss.tcbs.2`. All slots resolve directly as `&__start_tcbs[id]` with zero `sched_slots[]` pointer indirection. Zero-initialized `.bss` means `sched_init()` requires no zeroing loops on embedded targets.
- **Packed `task_t`:** `task_t` (`kernel/include/kernel/task_layout.h`) packs `stack_ptr` at offset `0`, pointers (`stack_base`, `exit_value`, `held_mutexes`, `waitq`), `tick_t deadline`, `task_errno`, and 1-byte indices (`28 B` on 32-bit ARM benchmark config; `64 B` on 64-bit host).
- **Tickless Deadlines:** Monotonic `tick_t` wraps safely in 32-bit (`COUNTER_BITS=32`, default) or 64-bit (`COUNTER_BITS=64`) using constant-ratio `TICKS_PER_US = COUNTER_HZ / 1000000ULL`, avoiding 64-bit division helpers on Cortex-M4.
- **Wait Queues & Events:** `waitq_t` is a 2-byte (`head`, `tail`) FIFO task list. `event_t` (`8 B`) blocks tasks on `waitq_t` under one critical section (`event_wait_any`, `event_wait_all`) without `task_yield()` spinning.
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
| `kernel/include/kernel/sync.h` | Native `mutex_t` (with nested PI) and 2-byte `cond_t` API (`ENABLE_SYNC`, `MUTEX_PRIORITY_INHERIT`, `ENABLE_CONDVAR`) |
| `kernel/include/kernel/task.h` | `TASK_DEFINE`, `TASK_STACK_DEFINE`, `task_create_static`, `task_create`, `task_exit`, `task_join`, `task_detach` |
| `kernel/include/kernel/task_layout.h` | Packed `task_t` layout, `task_state_t`, `TASK_NONE` |
| `kernel/include/kernel/time.h` | `tick_t`, `time_counter_hz()`, `time_now()`, `time_elapsed_us()`, checked `task_sleep_us/ms`, `task_sleep_ticks`, `task_sleep_until` |
| `kernel/include/kernel/waitq.h` | 2-byte `waitq_t`, `waitq_wait_locked`, `waitq_wake_one`, `waitq_wake_all` |
| `kernel/src/sched.c` | Core tickless priority scheduler, wait queues, deadline queue, `sched_idle_task` (`.bss.tcbs.0`) |
| `kernel/src/sched_priv.h` | Private scheduler declarations and `sched_ctz32()` shared across `kernel/src/*.c` |
| `kernel/src/event.c` | Kernel blocking `event_t` implementation |
| `kernel/src/sync.c` | Optional `mutex_t` (with nested PI chain scan) and `cond_t` (`KERNEL_MODULES=sync`) |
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

## `CONFIG_KEYS`

`KERNEL_KEYS`: `TARGET_ARMV7EM`, `BUILD_DEBUG`, `ENABLE_SYNC`, `ENABLE_DYN_TASK`, `MAX_DYNAMIC_TASKS`, `ENABLE_TASK_JOIN`, `ENABLE_TASK_ERRNO`, `ENABLE_STACK_GUARD`, `RR_SLICE_US`.

## Build and Test

```sh
make -C kernel test
make -C kernel test BUILD=release
make -C kernel test TOOLCHAIN=clang
make -C kernel bench
```
