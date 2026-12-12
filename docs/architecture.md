# Kernel Architecture

## Mental model

A [task](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#task) is a small job the [kernel](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#kernel) can pause and resume.

The [scheduler](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#scheduler) chooses which ready task gets the CPU. A CPU-specific [architecture backend](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#architecture-backend) saves and restores the registers needed to switch between tasks.

The parent KokoOS [architecture chapter](https://github.com/0-Whoami/KokoOS/blob/master/docs/internals/Architecture.md) describes the full system layers, OS boot flow, [linker sections](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#linker-section), and system-wide memory layout. This page focuses on the kernel's own objects and startup calls, so it remains useful in a standalone kernel checkout.

## Walkthrough

1. `sched_init()` calls `arch_init()`, clears the task tables and queues, and creates the [idle task](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#idle-task).
2. A task-creation call reserves a [task slot](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#task-slot), initializes its [task control block (TCB)](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#tcb) and stack through `arch_stack_init()`, then puts it on a [ready queue](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#ready-queue).
3. `sched_start()` removes the highest-[priority](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#priority) ready task from its queue and calls `arch_start_first_task()`.
4. Later, the scheduler selects a task and asks the architecture backend to switch or defer the [context switch](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#context-switch). The host backend switches immediately. [ARMv7E-M](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#armv7e-m) pends [PendSV](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#pendsv).
5. When no user task can run, the idle task waits for an [interrupt](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#irq) or the next sleep deadline. On the host, `sched_start()` returns after every user task has exited and no sleepers remain.

## Exact specification

The scheduler's memory model pairs a fixed slot table with a dedicated idle task. User tasks can use caller-owned [static allocation](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#static-allocation) or the preallocated [dynamic task pool](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#dynamic-task-pool). The system-wide app and OS memory layout is documented in the parent architecture chapter linked above.

<details>
<summary>Task storage, configuration, and acceleration</summary>

### Task storage

| Object in `src/sched.c` | Configuration | Behavior |
|---|---|---|
| `task_slots[MAX_TASKS]` | Always present | Maps slot IDs to TCB pointers. Slot `0` is reserved for idle; user IDs are `1..MAX_TASKS-1`. |
| `idle_task` and `idle_stack[IDLE_STACK_SIZE]` | Always present | Dedicated idle TCB and stack. The stack is aligned to `TASK_STACK_ALIGN`. |
| `dyn_tasks[MAX_DYNAMIC_TASKS]` | `MAX_DYNAMIC_TASKS > 0` | Preallocated TCBs used by `sched_task_create()`. |
| `default_stacks[MAX_DYNAMIC_TASKS][DEFAULT_STACK_SIZE]` | `MAX_DYNAMIC_TASKS > 0` | Default stacks used by dynamic tasks whose `stack_addr` is `NULL`. |

Static task creation (`sched_task_create_static()`) uses the caller's TCB and stack and does not consume either dynamic pool. The kernel uses [zero-heap](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#zero-heap) storage; these kernel sources contain no heap-allocation calls.

`TASK_STACK_ALIGN` is `16` bytes without `HAS_MPU` and `32` bytes with `HAS_MPU`. User stacks must be at least `512` bytes. `IDLE_STACK_SIZE` must be at least `256` bytes; its default is `8192` on `TARGET_HOST` and `512` otherwise.

### Compile-time limits and feature switches

The defaults and `_Static_assert` checks are in `include/config_defaults.h`. These are [compile-time](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#compile-time) settings.

| Setting | Default | Verified constraint or effect |
|---|---:|---|
| `MAX_TASKS` | `16` | `2..254`; slot `0` is idle and `0xFF` is the `TASK_NONE` sentinel. |
| `MAX_DYNAMIC_TASKS` | `8` | `0..MAX_TASKS-1`; `0` omits the dynamic TCB and default-stack arrays. |
| `MAX_PRIORITIES` | `32` | `2..32`; the last level is reserved for idle. |
| `TICK_HZ` | `1000` | Must be at least `1`; host targets are capped at `1,000,000,000`. |
| `ENABLE_TASK_JOIN` | `1` | `0` omits join state and makes join return `ENOSYS`. |
| `ENABLE_TASK_ERRNO` | `1` | `0` uses the shared boot `errno` slot instead of per-task storage. |
| `ENABLE_CONDVAR` | `1` | `0` omits condition-variable function implementations. |
| `MUTEX_PRIORITY_INHERIT` | `1` | `0` omits `base_priority` and mutex priority-boost/restore logic. |
| `ENABLE_SLEEP_HOOKS` | `1` | `0` omits the weak sleep-entry and sleep-exit hook calls around `arch_idle_sleep()`. |
| `ENABLE_STACK_GUARD` | `0` | Enables stack-canary initialization and checks. |
| `HAS_MPU` | `0` | Enables the ARMv7E-M 32-byte [MPU](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#mpu) no-access stack guard; unsupported with `TARGET_HOST`. |
| `SCHED_ROUND_ROBIN` | `1` | Enables equal-priority rotation. |
| `SCHED_RR_TICKS` | `1` | Must be at least `1`; with round-robin enabled, controls the tick slice. |

When `ENABLE_SLEEP_HOOKS` is non-zero, `src/sched.c` calls weak [sleep hooks](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#sleep-hook) `sched_on_sleep_enter()` and `sched_on_sleep_exit()` immediately before and after `arch_idle_sleep()`. Their kernel defaults do nothing, so a standalone backend does not need an OS layer.

### Hardware acceleration

`include/accel.h` selects implementations at compile time:

- `accel_crc32()` uses `arch_accel_crc32()` when `HAS_CRC` is non-zero. Otherwise, `CRC32_FAST` selects bit-by-bit (`0`), a 16-entry nibble table (`1`), or a 256-entry byte table (`2`).
- `accel_copy()` uses `arch_accel_copy()` when `HAS_DMA` is non-zero and `__builtin_memcpy` otherwise.
- `accel_dot_i16()` uses ARMv7E-M `smlad` when both `HAS_DSP` and `TARGET_ARMV7EM` are non-zero; otherwise it uses scalar arithmetic.

These are inline header implementations. The selected path is determined by preprocessor settings, not by a run-time function table.

</details>
