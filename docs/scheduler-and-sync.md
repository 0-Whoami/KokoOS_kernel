# Scheduler and synchronization

A KokoOS task is a unit of execution with a private stack and a scheduler-owned
[task control block](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#tcb).
The scheduler selects runnable tasks, records blocked and sleeping tasks, and
coordinates thread and mutex operations. Its design is deliberately small:
fixed arrays hold task and queue state, and all mutable scheduler state is
protected by the architecture interrupt lock.

This chapter documents the kernel implementation in `src/sched.c` and
`src/pthread.c`. The public declarations are in `include/sched.h`,
`include/pthread.h`, and `include/errno.h`.

## Design and execution model

The scheduler uses a fixed priority queue. Priority `0` is highest. User tasks
may use priorities from `0` through `MAX_PRIORITIES - 2`; priority
`MAX_PRIORITIES - 1` belongs to the permanently resident idle task.

<figure>
  <img src="https://raw.githubusercontent.com/0-Whoami/KokoOS/master/docs/assets/scheduler-operation.svg"
       alt="Scheduler decision flow from tick synchronization and sleeper wakeup through ready queue selection and context switch."
       width="720">
  <figcaption>Decision path in `sched_reschedule_locked()`.</figcaption>
</figure>

The scheduler maintains one FIFO ready queue per user priority. `ready_mask`
contains one bit per queue. Selecting a task is therefore a constant-time
lowest-set-bit operation. Equal-priority tasks rotate only when
`SCHED_ROUND_ROBIN` is enabled.

The scheduler does not allocate memory. It owns:

- `task_slots[MAX_TASKS]`, which maps task IDs to TCBs;
- `idle_task` and `idle_stack`;
- optional `dyn_tasks[MAX_DYNAMIC_TASKS]` and paired default stacks;
- per-priority ready queues;
- a tick-ordered sleep list;
- wait queues embedded in mutexes, condition variables, and join operations.

The scheduler is not a general-purpose allocator. A dynamic task consumes one
dynamic TCB, one default stack if the caller supplied no stack, and one task
slot. A static task consumes one caller-owned TCB and stack plus one task slot.
The dynamic pool is only a pool of TCB and stack storage; it does not create
additional task slots.

## Scheduler state

The following variables are defined in `src/sched.c`. They are initialized in
`sched_init()` and accessed only while the architecture interrupt lock is held,
except where a specific interrupt or architecture path is noted.

| Variable | Type and scope | Purpose | Initialization and use |
|---|---|---|---|
| `task_slots` | `static task_t *[MAX_TASKS]` | Maps slot IDs to active TCBs; slot 0 is idle | Cleared by `sched_init()`; updated by task setup, exit, join, and detach |
| `idle_task` | `static task_t` | Permanent idle TCB | Initialized by `task_setup()` in `sched_init()` |
| `idle_stack` | `static uint8_t[]` | Idle task stack | Statically allocated and aligned to `TASK_STACK_ALIGN` |
| `dyn_tasks` | `static task_t[]`, optional | Reusable dynamic TCB pool | Marked `TASK_UNUSED`; allocated and reclaimed by task creation and exit |
| `default_stacks` | `static uint8_t[][]`, optional | Default stack paired with each dynamic TCB | Selected when `sched_task_create()` receives a null stack |
| `ready_mask` | `static uint32_t` | Indicates non-empty user-priority queues | Cleared at initialization; set and cleared by queue insertion/removal |
| `ready_head`, `ready_tail` | `static uint8_t[]` | FIFO queue endpoints for each priority | Cleared at initialization; modified by ready-queue helpers |
| `sleep_head` | `static uint8_t` | Head of the tick-ordered sleep list | Set to `TASK_NONE`; updated by sleep insertion and wake |
| `sched_current_task` | global `task_t *` | Currently executing task | Set by `sched_start()` and context-switch paths |
| `sched_pending_next_task` | global `task_t *` | ARM task selected for deferred `PendSV` | Set by the scheduler and consumed by `PendSV_Handler` |
| `sched_tick_count` | global volatile `uint32_t` | Monotonic tick clock | Incremented by `sched_tick_isr()`; polled on host |
| `active_user_tasks` | `static uint16_t` | Number of live user tasks | Incremented on creation; decremented on exit |
| `boot_errno` | `static int` | Shared errno before scheduling or when task errno is disabled | Initialized to zero in `sched_init()` |
| `free_slots_mask` | `static uint32_t`, when `MAX_TASKS <= 32` | Free user-slot bitmap | Initialized to bits 1 through `MAX_TASKS-1`; updated on allocation/reclaim |
| `free_dyn_mask` | `static uint32_t`, optional | Free dynamic-TCB bitmap | Initialized for the pool; updated on allocation/reclaim |
| `rr_ticks` | `static uint8_t`, optional | Remaining ticks in a round-robin slice | Reset when switching tasks when `SCHED_RR_TICKS > 1` |

The same TCB fields are reused for several scheduler structures. `next` and
`prev` are task-slot indices in the currently applicable ready, sleep, or wait
queue. The union of `exit_value` and `wake_tick` is valid only in the matching
state: `exit_value` for a joinable dead task, and `wake_tick` for a sleeping
task.

## Task control block

`task_t` is defined in `include/sched.h`.

| Field | Type | Purpose | Written by |
|---|---|---|---|
| `stack_ptr` | `uint32_t *` | Saved architecture stack pointer or host context pointer | `task_setup()`, architecture switch, `PendSV_Handler` |
| `stack_base` | `void *` | Lowest stack address for guard and MPU checks | `task_setup()` when guard support is enabled |
| `exit_value` | `void *` | Value retained for a joiner | `sched_task_exit()` |
| `wake_tick` | `uint32_t` | Absolute deadline for a sleeping task | `sleep_insert()` |
| `task_errno` | `int` | Per-task error value | `errno_location()` callers |
| `id` | `uint8_t` | Index in `task_slots[]` | `task_setup()` |
| `priority` | `uint8_t` | Current effective scheduling priority | `task_setup()` and `sched_set_priority()` |
| `base_priority` | `uint8_t` | Priority restored after mutex inheritance | `task_setup()` and mutex unlock |
| `state` | `uint8_t` | Lifecycle state | Scheduler state transitions |
| `flags` | `uint8_t` | Detached and static-storage flags | Task creation and detach |
| `next`, `prev` | `uint8_t` | Doubly linked queue neighbors | Queue helpers |
| `joiner` | `uint8_t` | Slot waiting in `sched_task_join()` | `sched_task_join()` and `wake_joiner()` |

The `stack_ptr` member is first so the ARM assembly can update it through a
known TCB layout. A compile-time assertion checks this requirement.

## Task lifecycle

The task state machine has these transitions:

- `UNUSED` becomes `READY` when task storage is initialized.
- `READY` becomes `RUNNING` when the scheduler selects it.
- `RUNNING` returns to `READY` after a yield or preemption.
- `RUNNING` becomes `BLOCKED` on a wait queue or join.
- `RUNNING` becomes `SLEEPING` for a tick deadline.
- `BLOCKED` and `SLEEPING` become `READY` after wakeup.
- `RUNNING` becomes `DEAD` for a joinable task, then `UNUSED` after reap.
- `RUNNING` becomes `UNUSED` immediately when detached or when join support
  is disabled.

The following transitions are implemented directly:

1. `sched_task_create_static()` or `sched_task_create()` reserves a slot and,
   when applicable, a dynamic TCB.
2. `task_setup()` initializes the TCB and calls `arch_stack_init()` to build a
   runnable CPU context.
3. `task_init_and_schedule()` increments `active_user_tasks`, enqueues the task,
   and immediately preempts the current task when the new task has a strictly
   higher priority.
4. `sched_start()` removes the highest-priority ready task and enters it.
5. A task can yield, sleep, block on a wait queue, or terminate.
6. `sched_task_exit()` changes a joinable task to `TASK_DEAD` or reclaims it
   immediately when detached. A joinable task remains in `task_slots[]` until
   `sched_task_join()` or `sched_task_detach()` reclaims it.

The scheduler never reuses a joinable task's slot while it is `TASK_DEAD`.
This preserves its exit value and lets a joiner retrieve it. `active_user_tasks`
is decremented at exit, not at reap, so the host idle task does not terminate
the process while a dead task still occupies a slot.

### Task creation constraints

`sched_task_create_static()` requires:

- non-null TCB, stack, and entry pointers;
- at least 512 bytes of stack;
- a user priority below `MAX_PRIORITIES - 1`;
- 32-byte stack alignment when `HAS_MPU` is enabled;
- a free task slot.

`sched_task_create()` additionally uses a dynamic TCB. If `MAX_DYNAMIC_TASKS`
is zero, it always returns `EAGAIN`. If the caller supplies a stack, it must
meet the same size and alignment rules. Otherwise, the paired
`default_stacks[index][DEFAULT_STACK_SIZE]` is used.

Both APIs return `EINVAL` for invalid parameters and `EAGAIN` for exhausted
resources. They acquire `arch_irq_lock()` and are not interrupt-safe.

## Ready queues and scheduling

The ready queue is a doubly linked list whose links are stored in `task_t`.
`ready_head[p]` and `ready_tail[p]` are the endpoints. `ready_mask` has bit `p`
set exactly when queue `p` is non-empty.

`sched_reschedule_locked()` performs the selection:

1. Synchronize host ticks and wake due sleepers.
2. Check the currently running task's stack guard.
3. If no task is ready, keep the running task when it is still runnable;
   otherwise switch to idle.
4. Find the highest-priority ready queue with `ready_mask`.
5. If the running task is already running and is not strictly lower in priority
   than the candidate, keep it. With round-robin enabled, equal-priority tasks
   are considered eligible to rotate.
6. Requeue the outgoing task if it is still runnable.
7. Remove the selected task from its ready queue and switch to it.

On the host, `switch_to_locked()` sets `sched_current_task` and calls
`arch_switch_context()` synchronously. On ARM, it records
`sched_pending_next_task` and calls `arch_yield()`, which sets PendSV. The
actual save and restore occurs later in `PendSV_Handler`.

When `SCHED_ROUND_ROBIN` is enabled, a task that calls `sched_yield()` is
requeued at the tail of its priority. Tick-based rotation is enabled only when
`SCHED_RR_TICKS > 1`; the scheduler resets `rr_ticks` on a switch and the tick
ISR rotates when the slice reaches zero. With round-robin disabled, a tick
does not preempt an equal-priority running task.

## Sleep and timer handling

`sched_sleep_ticks()` inserts the current task into `sleep_head`, ordered by
absolute `wake_tick`. The list uses the same `next` and `prev` fields as other
queues. A 32-bit modular comparison allows deadlines less than `2^31` ticks
apart to work across counter wrap.

On ARM, `SysTick_Handler()` calls `sched_tick_isr()`, increments
`sched_tick_count`, removes due tasks, and adds them to ready queues.
On the host, `sync_ticks()` reads `CLOCK_MONOTONIC` and performs the same
wakeup operation when the scheduler needs a tick update.

The idle task has separate behavior:

- On ARM, it calls `wfi()` and depends on an interrupt to resume.
- On host, it sleeps for the earliest deadline or a default 10 ticks.
- On host, it restores the boot context once no user task and no sleeping task
  remains.

Sleep hooks can run immediately before and after `arch_idle_sleep()`. They are
weak kernel defaults and are replaced by the OS layer when
`ENABLE_SLEEP_HOOKS` is enabled.

## Wait queues and synchronization

`sched_wait_enqueue()` appends the current task to a caller-provided FIFO,
marks it `TASK_BLOCKED`, and reschedules while the caller holds the interrupt
lock. The saved IRQ key is restored only after the task is awakened.

The wake helpers remove a task from the queue, mark it ready, and add it to
the appropriate ready queue:

- `sched_wait_wake_one()` wakes one task and reschedules if necessary.
- `sched_wait_wake_one_nosched()` wakes one without a switch.
- `sched_wait_wake_all()` wakes every task and performs one reschedule when a
  higher-priority task was released.

The caller must hold `arch_irq_lock()` or execute in an interrupt-masked
handler. These helpers do not validate the queue or ownership of the object
that contains it.

### Mutexes

`pthread_mutex_t` contains `owner`, `wait_head`, `wait_tail`, `locked`, and
`type`. The wait queue is FIFO and uses task IDs rather than pointers.

`pthread_mutex_lock()` performs the following sequence:

1. Mask scheduler preemption.
2. If the mutex is locked, optionally raise the owner's effective priority.
3. Append the caller to the mutex wait queue and block.
4. After wakeup, reacquire the interrupt lock and recheck `locked`.
5. Acquire the mutex and record the caller's task ID.

The recheck is required because wakeup does not transfer ownership atomically.
Another task may acquire the mutex before the woken task resumes.

`pthread_mutex_unlock()` verifies ownership, restores `base_priority` when
priority inheritance was active, clears the lock, and wakes one waiter.
Recursive locking is not supported. The implementation may deadlock if the
owner locks the same mutex again.

Priority inheritance is a temporary effective-priority change. It does not
change `base_priority`; unlock restores that value. The implementation does
not maintain a full inheritance dependency graph, but it raises the owner
when a higher-priority waiter is blocked.

### Condition variables

`pthread_cond_t` contains only two task-slot indices. It stores no predicate,
condition, or missed notification. `pthread_cond_wait()` therefore:

1. verifies that the caller owns the mutex;
2. releases the mutex without allowing a reschedule;
3. enqueues the task on the condition variable and blocks;
4. reacquires the mutex before returning.

Signal wakes one waiter. Broadcast wakes all. A caller must test the predicate
in a loop while holding the associated mutex. A notification can be lost if
the predicate changes and the waiter has not yet entered the wait queue.

`pthread_cond_destroy()` rejects a condition variable with queued waiters.
The condition-variable attribute object is currently a placeholder and
`pthread_cond_init()` ignores it.

### Join and detach

Join and detach are implemented by the scheduler:

- A joinable task enters `TASK_DEAD` on exit and retains its exit value.
- `sched_task_join()` blocks if the target is not dead, records one joiner,
  and reclaims the target after wakeup.
- A second joiner is rejected with `EINVAL`.
- `sched_task_detach()` marks an active task detached or immediately reclaims
  an already dead task.
- Detach fails with `EBUSY` if a joiner is already waiting.
- With `ENABLE_TASK_JOIN == 0`, join returns `ENOSYS` and exit immediately
  reclaims the task.

## Thread API and errno

`pthread_create()` is a thin adapter over `sched_task_create()`. It copies
`pthread_attr_t` values into scheduler arguments. When attributes are null,
the defaults are `DEFAULT_STACK_SIZE`, joinable state, and priority
`16` when `MAX_PRIORITIES > 17`, otherwise `MAX_PRIORITIES / 2`.

`pthread_t` is a `uint16_t` task-slot ID. `pthread_self()` returns `0` before
scheduling or from idle context. The status-returning APIs return `0` on
success and positive error values.

When `ENABLE_TASK_ERRNO` is enabled, `errno_location()` returns
`task_errno` for the current task after scheduling starts. Before scheduling,
and whenever task-local errno is disabled, it returns `boot_errno`. The shared
storage is therefore not thread-safe in those configurations.

## Exact API reference

The scheduler API is defined in `include/sched.h`. The primary calls and their
failure behavior are:

| Function | Success behavior | Error behavior |
|---|---|---|
| `sched_task_create()` | Allocates a dynamic TCB and task slot, initializes a stack, and queues the task | `EINVAL` for invalid input; `EAGAIN` for disabled pool or exhausted resources |
| `sched_task_create_static()` | Uses caller-owned TCB and stack and queues the task | `EINVAL` for invalid input; `EAGAIN` for no free slot |
| `sched_task_join()` | Waits, retrieves the exit value, and reclaims the target | `EINVAL` for invalid target or joiner; `ENOSYS` when joining is disabled |
| `sched_task_detach()` | Marks a task detached or reclaims a dead task | `EINVAL` for invalid target; `EBUSY` for an active joiner |
| `sched_sleep_ticks()` | Blocks until the requested absolute deadline | `0` ticks delegates to `sched_yield()` |
| `sched_wait_*()` | Manipulates a caller-owned FIFO wait queue | Empty wake calls return zero; queue operations require an IRQ lock |

The `pthread_*` wrappers use the same scheduler rules. `pthread_mutex_lock()`
and `pthread_cond_wait()` can block and are not interrupt-safe.

**Previous:** [Kernel architecture](./architecture.md) |
**Next:** [Architecture porting](./arch-porting.md)
