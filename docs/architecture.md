# Kernel architecture

The KokoOS kernel provides priority-preemptive tickless deadline scheduling,
native task and synchronization primitives, monotonic 64-bit timekeeping, and a
narrow architecture/board-timer contract. It has no dependency on POSIX,
libc, filesystems, devices, application registries, or heap allocation.

## Responsibilities and boundaries

1. `kernel/include/` declares the kernel-to-OS contract (`kernel_config.h`,
   `kernel_status.h`, `kernel_debug.h`, `sched.h`, `kernel_sync.h`, `arch.h`,
   `accel.h`).
2. `kernel/src/` implements mandatory core scheduling (`sched.c`,
   `sched_internal.h`): ready queues, 64-bit deadline queue, static task
   creation (`task_create_static()`), and atomic idle wait.
3. `kernel/modules/` holds optional facilities compiled and linked only when
   selected via `KERNEL_MODULES`: `sync.c`, `dyn_task.c`, `task_join.c`,
   `task_errno.c`, `stack_guard.c`, `periodic_tick.c`.
4. `kernel/arch/` implements CPU context, interrupt locking, and timer/idle
   primitives (`kernel/arch/host/arch.c`, `kernel/arch/host/host_test_hooks.h`,
   `kernel/arch/arm/armv7em/arch.c`, `kernel/arch/arm/armv7em/arch_inline.h`,
   `kernel/arch/arm/armv7em/context.S`).

Unselected modules produce zero compiled objects, zero static state, and zero
TCB fields via compile-time configuration gates in `kernel/include/kernel_config.h`.

## Kernel object model

`task_t` is declared in `kernel/include/sched.h`:

| Field | Type | Meaning |
|---|---|---|
| `stack_ptr` | `uint32_t *` | Saved stack pointer (asserted at offset 0 for `context.S`) |
| `stack_base` | `void *` | Lowest stack address (`ENABLE_STACK_GUARD || HAS_MPU`) |
| `deadline` | `uint64_t` | Absolute wake timestamp in `COUNTER_HZ` ticks |
| `exit_value` | `void *` | Exit value for `task_join()` (`ENABLE_TASK_JOIN`) |
| `task_errno` | `int` | Per-task error slot (`ENABLE_TASK_ERRNO`) |
| `held_mutexes` | `struct mutex *` | Held-mutex list for nested priority inheritance (`ENABLE_SYNC && MUTEX_PRIORITY_INHERIT`) |
| `id`, `priority`, `base_priority` | `uint8_t` | Slot ID, effective priority, and base priority |
| `state`, `flags` | `uint8_t` | Lifecycle state and `TASK_FLAG_*` bits |
| `next`, `prev` | `uint8_t` | Ready or wait-queue doubly linked slot indices |
| `timer_next`, `timer_prev` | `uint8_t` | Deadline-queue doubly linked slot indices |
| `wait_head`, `wait_tail`, `wait_rc` | `uint8_t *`, `int` | Timed wait cancellation links and status (`K_OK` / `K_ETIMEDOUT`) |
| `joiner` | `uint8_t` | Slot waiting in `task_join()` (`ENABLE_TASK_JOIN`) |

## Scheduler storage and initialization

`kernel/src/sched.c` owns `sched_slots[MAX_TASKS]`, `sched_idle_task`,
`idle_stack[IDLE_STACK_SIZE]`, `sched_ready_mask`, `sched_ready_head[]`,
`ready_tail[]`, `sleep_head`, `sched_current_task`, `sched_pending_next_task`,
and cached deadline state (`armed_deadline`, `armed_valid`).

Optional `kernel/modules/dyn_task.c` owns `dyn_tasks[MAX_DYNAMIC_TASKS]` and
`default_stacks[MAX_DYNAMIC_TASKS][DEFAULT_STACK_SIZE]`, omitted completely when
`ENABLE_DYN_TASK == 0`.

`sched_init()` resets architecture state, queues, slot bitmaps, and slot `0`
(`sched_idle_task`). The OS calls `sched_set_idle_hooks()` explicitly if sleep
callbacks are enabled (no weak OS callbacks live in the kernel). `sched_start()`
arms any initial deadline and transfers control to the highest-priority task.
