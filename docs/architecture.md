# Kernel architecture

The KokoOS kernel provides task scheduling, thread-style APIs, synchronization,
timing, and a narrow hardware abstraction. It does not provide a filesystem,
device registry, application loader, or heap allocator. Those responsibilities
belong to the parent KokoOS operating-system layer.

The kernel is also usable as a standalone component. The host backend supplies
POSIX fibers and monotonic time for tests. The ARMv7E-M backend supplies
exception frames, PendSV context switching, SysTick, BASEPRI locking, and
optional floating-point and MPU support.

## Responsibilities and boundaries

The kernel has three implementation layers:

1. `include/` declares the public scheduler, thread, errno, architecture, and
   acceleration interfaces.
2. `src/` implements scheduler state, task lifecycle, wait queues, thread
   wrappers, synchronization, and errno storage.
3. `arch/` implements the CPU-specific operations required by `include/arch.h`.

The scheduler depends on the architecture interface but not on the parent OS,
application headers, devices, or filesystem. This boundary allows the kernel
to be built independently. The parent OS supplies boot entry code and app
registration, then calls `sched_init()` and `sched_start()`.

The kernel's memory model is fixed at compile time. It has no heap allocation
calls. TCBs and stacks are either caller-owned or taken from compile-time
arrays. The scheduler reserves task slots independently from dynamic TCB
storage.

## Kernel object model

The central object is `task_t`, declared in `include/sched.h`.

| Field | Type | Meaning |
|---|---|---|
| `stack_ptr` | `uint32_t *` | Saved stack pointer; on host it is an opaque pointer to `ucontext_t` |
| `stack_base` | `void *` | Lowest stack address, present for guard or MPU support |
| `exit_value` / `wake_tick` | union | Join exit value or sleep deadline, selected by task state |
| `task_errno` | `int` | Per-task errno when `ENABLE_TASK_ERRNO` is enabled |
| `id` | `uint8_t` | Slot in `task_slots[]` |
| `priority` | `uint8_t` | Effective priority; lower values run first |
| `base_priority` | `uint8_t` | Priority restored after mutex inheritance |
| `state` | `uint8_t` | `TASK_UNUSED`, `TASK_READY`, `TASK_RUNNING`, `TASK_BLOCKED`, `TASK_SLEEPING`, or `TASK_DEAD` |
| `flags` | `uint8_t` | Detached and caller-owned/static storage flags |
| `next`, `prev` | `uint8_t` | Queue neighbors for ready, sleep, or wait lists |
| `joiner` | `uint8_t` | Task waiting to join this TCB |

The scheduler uses `task_t::next` and `task_t::prev` for every doubly linked
queue. A task cannot belong to more than one queue at a time. The queue owner
stores the head and tail indices; task-slot IDs are used instead of pointers so
queue links remain compact.

The `stack_ptr` field is first in `task_t`. `src/sched.c` asserts this layout
because the ARM assembly accesses the TCB's first member through a known
address.

## Scheduler storage and lifetime

`src/sched.c` owns the following static state:

| Object | Lifetime and initialization | Runtime effect |
|---|---|---|
| `task_slots[MAX_TASKS]` | Static; cleared by `sched_init()` | Maps task IDs to TCBs; slot 0 is reserved for idle |
| `idle_task` | Static; initialized by `task_setup()` | Permanent task that runs when no user task is ready |
| `idle_stack[IDLE_STACK_SIZE]` | Static; aligned to `TASK_STACK_ALIGN` | Dedicated idle stack |
| `dyn_tasks[MAX_DYNAMIC_TASKS]` | Static when pool is enabled; marked unused at init | Reusable TCB storage for `sched_task_create()` |
| `default_stacks[...]` | Static when pool is enabled; paired by pool index | Default stack for dynamic tasks without a caller stack |
| `ready_head`, `ready_tail` | Static; cleared at init | FIFO endpoints for each user priority |
| `ready_mask` | Static; cleared at init | Non-empty priority bitmap |
| `sleep_head` | Static; set to `TASK_NONE` | Earliest-deadline start of the sleep list |
| `sched_current_task` | Global; set during first task launch | Identifies the executing task |
| `sched_pending_next_task` | Global; used by ARM deferred switching | Stores the task selected before PendSV |
| `sched_tick_count` | Global volatile; reset at init | Monotonic 32-bit OS tick clock |
| `active_user_tasks` | Static; reset at init | Counts live user tasks, including joinable dead tasks |
| `boot_errno` | Static; reset at init | Shared errno fallback |

When `MAX_TASKS <= 32`, `free_slots_mask` identifies unused user slots. For
larger configurations, `alloc_task_slot()` scans `task_slots[]`. The dynamic
TCB pool uses the same bitmap optimization when `MAX_DYNAMIC_TASKS <= 32`.
These choices keep the common case compact without changing the externally
visible task IDs.

## Initialization and startup

`sched_init()` performs this sequence:

1. Call `arch_init()`.
2. Clear ready queues, the sleep list, current-task pointers, tick count,
   active-task count, and shared errno.
3. Initialize free-slot bitmaps or leave them for scan-based allocation.
4. Mark every dynamic TCB unused.
5. Initialize slot 0 with `idle_task`, `idle_stack`, idle priority, and the
   `idle_entry()` function.

No task may call `sched_*` or `pthread_*` before `sched_init()` completes.
The scheduler's public startup entry is `sched_start()`.

`sched_start()`:

1. Locks scheduler state.
2. Selects the highest-priority ready task, or idle if no task is ready.
3. Removes the selected task from its ready queue.
4. Marks it running and records it as `sched_current_task`.
5. Applies the initial MPU stack guard when enabled.
6. Unlocks interrupts and calls `arch_start_first_task()`.

The first task launch never returns on ARM. On the host, it returns to the
saved boot context when the idle task calls `arch_stop_scheduler()`.

## Task creation and ownership

Task creation is a two-stage operation:

1. Reserve resources.
2. Initialize and publish a runnable task.

`sched_task_create_static()` reserves a task slot and uses the caller's TCB
and stack. The caller owns both objects until task exit and reap. A joinable
task's TCB remains in use until `sched_task_join()` or
`sched_task_detach()` reclaims it.

`sched_task_create()` reserves a task slot and a dynamic TCB. If no stack is
supplied, it also selects the dynamic TCB's paired default stack. The
dynamic TCB and default stack are reclaimed at exit for detached tasks or at
join/detach for joinable tasks.

Both paths call `task_setup()`, which:

- places the TCB in `task_slots[]`;
- initializes ID, priority, base priority, flags, queue links, and errno;
- records `stack_base` for guard support;
- calls `arch_stack_init()` to build the initial context;
- initializes a stack canary when enabled;
- marks the task ready.

The entry function receives one opaque argument. The architecture's exit
callback is `sched_task_exit()`, so a normal return from the entry terminates
the task.

## Scheduling and context switching

The scheduler's decision is centralized in `sched_reschedule_locked()`.
It checks for due sleepers, validates the outgoing stack guard, chooses the
lowest set bit in `ready_mask`, and decides whether the running task remains
eligible.

With round-robin scheduling, an equal-priority task can replace the running
task. Without it, only a strictly higher-priority task preempts the current
task. The current task is requeued before the selected task is removed.

The host backend performs a synchronous `swapcontext()` call. The ARM backend
only marks the selected task in `sched_pending_next_task` and sets PendSV.
`PendSV_Handler` saves the outgoing registers to the process stack, calls
`arch_prepare_next_task()` when guard or MPU support requires scheduler-side
updates, restores the incoming registers, and updates `sched_current_task`.

The ARM context frame is constructed by `arch_stack_init()`:

- hardware exception frame: xPSR with T set, halfword-aligned entry PC, exit
  handler, R12, R3-R0; the PC's low bit is clear because exception return
  takes Thumb state from xPSR;
- optional `EXC_RETURN` slot when the FPU is enabled;
- software-saved R11-R4;
- optional S16-S31 saved by PendSV for an active floating-point context.

The initial stack top is aligned to eight bytes. The first launch switches
Thread mode to PSP, clears BASEPRI, enables interrupts, restores the function
pointer's Thumb bit for its direct branch, and enters the entry point.

## Tick and sleep handling

`sched_tick_count` is a 32-bit monotonic tick counter. ARM SysTick invokes
`sched_tick_isr()`. The host backend polls `arch_tick_now()`, derived from
`CLOCK_MONOTONIC`, when scheduler operations need a current tick.

Sleeping tasks are inserted in ascending absolute `wake_tick` order. The
comparison is modular and supports deadlines less than `2^31` ticks apart
across counter wrap.

`sched_sleep_ticks(0)` delegates to `sched_yield()`. A non-zero sleep:

1. records the current tick;
2. changes the task to `TASK_SLEEPING`;
3. inserts it in the sleep list;
4. reschedules.

Due tasks are removed from the list and added to their priority ready queues.
The host idle task sleeps until the earliest deadline or ten ticks; the ARM
idle task executes `wfi` and resumes on an interrupt.

## Synchronization and concurrency

All scheduler data is modified under `arch_irq_lock()`. The lock is a
nesting-aware critical section:

- ARM stores the previous BASEPRI and raises it to `KERNEL_IRQ_PRIO`;
- host increments `irq_depth` because cooperative fibers do not receive
  asynchronous signal preemption.

The lock protects task-slot allocation, queues, task state, tick updates,
and synchronization metadata. A wait operation releases the IRQ lock as part
of scheduling and restores the caller's saved key after wakeup. The scheduler
therefore cannot race with queue modification during a context switch.

Mutex and condition-variable wait queues are not separate heap objects. Their
head and tail are fields in the synchronization object, and task links are
stored in the TCB.

## Hardware acceleration

`include/accel.h` selects implementations at compile time:

- CRC-32 uses a hardware backend when `HAS_CRC`; otherwise one of three
  software tables or a bit loop selected by `CRC32_FAST`.
- Copy uses `arch_accel_copy()` when `HAS_DMA`; otherwise `__builtin_memcpy`.
- Signed 16-bit dot product uses ARM `smlad` when `HAS_DSP` and
  `TARGET_ARMV7EM`; otherwise scalar arithmetic.

The selected implementation is compiled inline. There is no runtime dispatch
table.

## Standalone build

The standalone kernel build uses `arch/host/arch.c`, `src/sched.c`,
`src/pthread.c`, and `include/`. The parent root `make test` compiles the
kernel tests against this backend. The kernel does not require the parent OS
device or application layers.

**Previous:** [Kernel README](../readme.md) |
**Next:** [Scheduler and synchronization](./scheduler-and-sync.md)
