# KokoOS kernel

The KokoOS kernel is a fixed-memory, priority-preemptive tickless deadline
scheduler with native task, synchronization, monotonic time, and CPU
architecture interfaces. It has zero dependency on POSIX, libc, filesystems,
drivers, or parent OS headers.

It builds independently via `kernel/Makefile` (`make -C kernel test`) or as a
library integrated by the parent firmware build.

## Design

The kernel owns task slots, static/optional pooled TCBs, ready queues, an
ascending 64-bit deadline queue, wait queues, and optional compile-time modules.
It uses compile-time arrays or caller-owned storage and never calls `malloc` or
`free`.

Priority zero is highest. User tasks occupy priorities `0..MAX_PRIORITIES - 2`;
the idle task permanently occupies `MAX_PRIORITIES - 1`. The ready bitmap selects
the highest-priority runnable task in constant time.

By default the kernel is tickless: `arch_deadline_set()` arms the earliest
sleep, timed-wait, or active round-robin peer deadline, and
`arch_deadline_disable()` disarms the hardware compare when idle with no pending
deadlines. Legacy periodic tick mode (`ENABLE_PERIODIC_TICK=1`) is opt-in.

## Components

| Path | Responsibility |
|---|---|
| `kernel/include/kernel_config.h` | Compile-time kernel defaults and `_Static_assert` checks |
| `kernel/include/kernel_status.h` | Native kernel status codes (`K_OK`, `K_EINVAL`, etc.) |
| `kernel/include/kernel_debug.h` | Debug-only `KERNEL_ASSERT()` invariant macros |
| `kernel/include/sched.h` | Task states, `task_t`, scheduler, sleep, and wait-queue APIs |
| `kernel/include/kernel_sync.h` | Native `mutex_t` and `cond_t` declarations (`ENABLE_SYNC`) |
| `kernel/include/arch.h` | Architecture and board-timer contract |
| `kernel/include/accel.h` | Compile-time hardware acceleration dispatch |
| `kernel/src/sched.c` | Core scheduler, 64-bit deadline queue, and static task storage |
| `kernel/src/sched_internal.h` | Internal scheduler helpers shared with `kernel/modules/` |
| `kernel/modules/sync.c` | Optional mutex (with nested priority inheritance) and condvar (`sync`) |
| `kernel/modules/dyn_task.c` | Optional dynamic TCB and default-stack pool (`dyn_task`) |
| `kernel/modules/task_join.c` | Optional `task_join()` and `task_detach()` (`join`) |
| `kernel/modules/task_errno.c` | Optional per-task `task_errno_ptr()` (`task_errno`) |
| `kernel/modules/stack_guard.c` | Optional stack-guard overflow handler (`stack_guard`) |
| `kernel/modules/periodic_tick.c` | Optional periodic tick ISR (`periodic_tick`) |
| `kernel/arch/host/arch.c` | Host `ucontext_t` fiber, `CLOCK_MONOTONIC`, and fake-clock HAL |
| `kernel/arch/host/host_test_hooks.h` | Deterministic fake-clock test hooks for host unit tests |
| `kernel/arch/arm/armv7em/` | ARMv7E-M `PendSV`, `BASEPRI`, atomic `WFI`, FPU, and MPU HAL |
| `kernel/tests/` | Standalone host unit tests and microbenchmarks |

## Build and test

Run directly inside `kernel/` or from the parent repository:

```sh
make -C kernel test
make -C kernel test BUILD=release
make -C kernel bench
make -C kernel KERNEL_MODULES="sync dyn_task join"
```

## Documentation

- [Kernel architecture](./docs/architecture.md)
- [Scheduler and synchronization](./docs/scheduler-and-sync.md)
- [Architecture porting](./docs/arch-porting.md)
- [Parent KokoOS architecture](https://github.com/0-Whoami/KokoOS/blob/master/docs/internals/Architecture.md)
