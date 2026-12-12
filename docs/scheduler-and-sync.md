# Scheduler and Synchronization

## Mental model

The [scheduler](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#scheduler) keeps each [task](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#task) in a line until it can run.

A [priority](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#priority) number says which line goes first; the smallest number runs first.

A [mutex](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#mutex) lets one task at a time use shared data. A [condition variable](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#condition-variable) lets a task wait for a change.

<figure>
  <img src="https://raw.githubusercontent.com/0-Whoami/KokoOS/master/docs/assets/kernel-task-lifecycle.svg"
       alt="Task states: unused, ready, running, blocked, sleeping, and dead, with transitions for create, schedule, wait, sleep, wake, exit, join, and detach."
       width="720">
  <figcaption>Task states and the operations that move tasks between them.</figcaption>
</figure>

## Walkthrough

1. Creating a task assigns a slot and adds the task to the tail of its [ready queue](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#ready-queue).
2. The scheduler chooses the lowest-numbered non-empty priority by finding the lowest set bit in `ready_mask`.
3. A running task may yield, sleep until a [tick](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#tick) deadline, or block on a join or synchronization [wait queue](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#wait-queue).
4. A wake operation puts the task back on its priority queue. If it has higher priority than the running task, the scheduler may switch to it.
5. A mutex waiter rechecks the lock after waking. A condition-variable waiter reacquires its mutex before `pthread_cond_wait()` returns.

## Exact specification

The implementation is in `src/sched.c` and `src/pthread.c`. Public declarations and feature gates are in `include/sched.h` and `include/pthread.h`.

<details>
<summary>Scheduler policy, task APIs, and synchronization contracts</summary>

### [Task slots](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#task-slot), priorities, and state

- `TASK_NONE` is `0xFFu`. `MAX_TASKS` is constrained to `2..254`, so valid slots fit in an 8-bit index and `0xFF` remains a sentinel.
- Slot `0` is the [idle task](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#idle-task). User-task IDs are `1..MAX_TASKS-1`.
- Priority `0` is highest. User priorities are `0..MAX_PRIORITIES-2`; `MAX_PRIORITIES-1` is reserved for idle.
- `task_state_t` defines `TASK_UNUSED`, `TASK_READY`, `TASK_RUNNING`, `TASK_BLOCKED`, `TASK_SLEEPING`, and `TASK_DEAD`.
- With `MAX_TASKS <= 32`, `free_slots_mask` selects a free slot by a trailing-zero count. With larger values, `alloc_task_slot()` scans the slots.

### Ready queues and scheduling

Each user priority has a doubly linked FIFO ready queue. `ready_mask` has bit `p` set exactly when priority `p` has a ready user task. The scheduler chooses the lowest set bit with `arch_count_trailing_zeros32()`. The idle task is not in this bitmap; it runs when no user task is ready.

When [round-robin scheduling](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#round-robin-scheduling) is enabled, equal-priority tasks rotate on `sched_yield()` and on ticks according to `SCHED_RR_TICKS`. With the default slice of `1`, rotation can occur each tick. With round-robin disabled, an equal-priority ready task does not preempt the current task on a tick.

`sched_reschedule_locked()` has a no-switch path when the running task remains strictly higher priority than all ready tasks. The scheduler holds the architecture [IRQ](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#irq) lock while it updates queues. A call to `sched_wait_enqueue()` requires the caller to hold that lock and passes the saved key so the lock is restored after the task wakes.

### Sleep and wake

Sleeping tasks are kept in a doubly linked [sleep list](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#sleep-list) ordered by ascending absolute `wake_tick`. `sched_sleep_ticks(ticks)` inserts the running task at `sched_tick_count + ticks`; `ticks == 0` calls `sched_yield()`. The 32-bit tick comparison is wrap-aware for deadlines less than `2^31` ticks apart.

On interrupt-driven targets, `sched_tick_isr()` increments `sched_tick_count` and moves due sleepers to their ready queues. On `TARGET_HOST`, `sync_ticks()` polls `arch_tick_now()`. When no task is ready, the host idle task sleeps until the earliest deadline or a default wait of `10` ticks. The ARM idle backend executes `wfi` and wakes on the next interrupt.

### Task API

The public signatures below are declared in `include/sched.h`.

```c
void sched_init(void);
void sched_start(void);
int sched_task_create(uint16_t *out_id, void *stack_addr, size_t stack_bytes,
                      uint8_t priority, uint8_t detached,
                      void *(*entry)(void *), void *arg);
int sched_task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes,
                             uint8_t priority, uint8_t detached,
                             void *(*entry)(void *), void *arg, uint16_t *out_id);
_Noreturn void sched_task_exit(void *exit_value);
int sched_task_join(uint16_t id, void **out_value);
int sched_task_detach(uint16_t id);
void sched_yield(void);
void sched_sleep_ticks(uint32_t ticks);
task_t *sched_task(uint8_t id);
void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key);
int sched_wait_wake_one_nosched(uint8_t *head, uint8_t *tail);
int sched_wait_wake_one(uint8_t *head, uint8_t *tail);
int sched_wait_wake_all(uint8_t *head, uint8_t *tail);
void sched_set_priority(task_t *task, uint8_t priority);
void sched_tick_isr(void);
```

| Function | Contract |
|---|---|
| `sched_init()` | Calls `arch_init()`, clears queues and slots, initializes dynamic [TCBs](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#tcb) if enabled, and creates the idle task at slot `0`. |
| `sched_start()` | Starts the highest-priority ready task, or idle if none is ready. It returns on host after all user tasks exit and sleepers are gone. |
| `sched_task_create_static(tcb, stack, bytes, priority, detached, entry, arg, out_id)` | Uses caller-owned TCB and stack. Requires non-`NULL` TCB, stack, and entry; stack size at least `512`; a user priority; and 32-byte stack alignment when `HAS_MPU`. Returns `EINVAL` for invalid input and `EAGAIN` if no user slot is free. |
| `sched_task_create(out_id, stack, bytes, priority, detached, entry, arg)` | Uses the [dynamic task pool](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#dynamic-task-pool) and, if `stack == NULL`, its paired default stack. With the pool enabled, invalid input returns `EINVAL` and an exhausted pool or slots return `EAGAIN`. With the pool disabled, it always returns `EAGAIN`. |
| `sched_task(id)` | Returns the slot's TCB pointer, or `NULL` when `id >= MAX_TASKS` or the slot is vacant. |
| `sched_yield()` | Asks the scheduler to reschedule. An equal-priority peer rotates in only when `SCHED_ROUND_ROBIN` is enabled. |
| `sched_sleep_ticks(ticks)` | Sleeps for at least the requested ticks; `0` yields instead. |
| `sched_task_exit(value)` | Never returns. Joinable tasks become `TASK_DEAD` when joining is enabled; detached tasks or tasks with joining disabled have their slots reclaimed. |
| `sched_task_join(id, out)` | Waits for a joinable task and reclaims its slot. Returns `ENOSYS` when joining is disabled and `EINVAL` for invalid, self, detached, or already-joined targets. |
| `sched_task_detach(id)` | Marks a task detached or reclaims an exited task. Returns `EBUSY` if a joiner is already waiting. |

User [task slots](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#task-slot) are not the same as dynamic TCBs. [Static allocation](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#static-allocation) can still use a slot when `MAX_DYNAMIC_TASKS` is `0`.

### Wait queues

Wait queues store FIFO task-slot indices in the `next` and `prev` fields of each `task_t`.

- `sched_wait_enqueue(head, tail, key)` appends the current task, marks it `TASK_BLOCKED`, reschedules, then restores `key` when the task runs again. The caller must hold `arch_irq_lock()`.
- `sched_wait_wake_one(head, tail)` wakes one task and reschedules if that task has higher priority than the current task. It returns `1` when a task was woken and `0` for an empty queue.
- `sched_wait_wake_one_nosched(head, tail)` wakes one without rescheduling. It returns `1` only when the woken task has strictly higher priority than the current task.
- `sched_wait_wake_all(head, tail)` wakes every task and reschedules if needed. It returns the number of tasks woken.

The wake helpers that manipulate queues require the IRQ lock, or execution within an interrupt-masked handler.

### POSIX-style thread and mutex API

The relevant `pthread_*` declarations are in `include/pthread.h`.

| Signature | Behavior and errors |
|---|---|
| `int pthread_attr_init(pthread_attr_t *attr)` | Sets default stack size, priority, and joinable state; `EINVAL` for `NULL`. |
| `int pthread_attr_destroy(pthread_attr_t *attr)` | Returns `EINVAL` for `NULL`, otherwise `0`. |
| `int pthread_attr_setstack(pthread_attr_t *attr, void *stack_addr, size_t stack_size)` | Sets caller-owned stack; `EINVAL` for `NULL` input or size below `512`. |
| `int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stack_size)` | Sets stack size; `EINVAL` for `NULL` attributes or size below `512`. |
| `int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate)` | Accepts `PTHREAD_CREATE_JOINABLE` or `PTHREAD_CREATE_DETACHED`; otherwise `EINVAL`. |
| `int pthread_attr_setpriority(pthread_attr_t *attr, uint8_t priority)` | Accepts priorities below `MAX_PRIORITIES - 1`; otherwise `EINVAL`. |
| `int pthread_create(pthread_t *restrict thread, const pthread_attr_t *restrict attr, void *(*start_routine)(void *), void *restrict arg)` | Creates a task; `EINVAL` for a `NULL` thread or start routine, with task-creation errors propagated. |
| `_Noreturn void pthread_exit(void *retval)` | Exits the calling thread and passes `retval` to a joiner. |
| `int pthread_join(pthread_t thread, void **retval)` | Waits and reclaims the target; returns `ENOSYS` when `ENABLE_TASK_JOIN == 0`. |
| `int pthread_detach(pthread_t thread)` | Marks the thread detached or reclaims an exited thread; may return `EINVAL` or `EBUSY`. |
| `pthread_t pthread_self(void)` | Returns the current task slot ID, or `0` before scheduling or in idle context. |
| `int pthread_yield(void)` | Calls `sched_yield()` and returns `0`. |

`pthread_t` is `uint16_t` and stores a user task slot ID. The [POSIX](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#posix)-style `pthread_*` functions that return status use `0` for success and positive error codes such as `EINVAL`, `EBUSY`, `EPERM`, `EAGAIN`, and `ENOSYS`.

`pthread_create()` delegates to `sched_task_create()`. If its attributes pointer is `NULL`, the default stack size is `DEFAULT_STACK_SIZE`, the thread is joinable, and its priority is `16` when `MAX_PRIORITIES > 17` or `MAX_PRIORITIES / 2` otherwise.

`pthread_mutex_t` is a five-byte object containing the owner slot, FIFO waiter head and tail, lock state, and type. `PTHREAD_MUTEX_INITIALIZER` and `MUTEX_DEFINE(name)` initialize an unlocked mutex. `pthread_mutex_lock()` blocks while held; `pthread_mutex_trylock()` returns `EBUSY` if held. `pthread_mutex_unlock()` returns `EPERM` if the caller does not own the locked mutex.

| Signature | Behavior and errors |
|---|---|
| `int pthread_mutex_init(pthread_mutex_t *restrict mutex, const pthread_mutexattr_t *restrict attr)` | Initializes the mutex and copies `attr->type` when non-`NULL`; `EINVAL` for a `NULL` mutex. |
| `int pthread_mutex_destroy(pthread_mutex_t *mutex)` | Returns `EBUSY` if locked, `EINVAL` for `NULL`, else `0`. |
| `int pthread_mutex_lock(pthread_mutex_t *mutex)` | Locks or blocks; `EINVAL` for `NULL`. |
| `int pthread_mutex_trylock(pthread_mutex_t *mutex)` | Does not block; returns `EBUSY` if already locked or `EINVAL` for `NULL`. |
| `int pthread_mutex_unlock(pthread_mutex_t *mutex)` | Unlocks; returns `EPERM` if unlocked or owned by another task, `EINVAL` for `NULL`. |

When [priority inheritance](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#priority-inheritance) is enabled with `MUTEX_PRIORITY_INHERIT`, a higher-priority waiter temporarily raises the owner's effective priority. Unlock restores the owner's `base_priority` and wakes one waiter.

### Condition variables and task-local errno

When `ENABLE_CONDVAR` is non-zero, `pthread_cond_t` contains two waiter indices and is two bytes. `PTHREAD_COND_INITIALIZER` and `COND_DEFINE(name)` create an empty condition variable. `pthread_cond_wait()` releases the mutex, queues the task on the condition variable, then reacquires the mutex before returning. `pthread_cond_signal()` wakes one waiter; `pthread_cond_broadcast()` wakes all waiters. Destroying a condition variable with waiters returns `EBUSY`.

| Signature | Behavior and errors |
|---|---|
| `int pthread_cond_init(pthread_cond_t *restrict cond, const pthread_condattr_t *restrict attr)` | Initializes an empty condition variable; ignores `attr` and returns `EINVAL` for a `NULL` condition variable. |
| `int pthread_cond_destroy(pthread_cond_t *cond)` | Returns `EBUSY` when waiters remain, `EINVAL` for `NULL`, else `0`. |
| `int pthread_cond_wait(pthread_cond_t *restrict cond, pthread_mutex_t *restrict mutex)` | Releases the owned mutex, waits, then reacquires it; `EINVAL` for `NULL` and `EPERM` when the mutex is not owned. |
| `int pthread_cond_signal(pthread_cond_t *cond)` | Wakes one waiter; returns `EINVAL` for `NULL`. |
| `int pthread_cond_broadcast(pthread_cond_t *cond)` | Wakes all waiters; returns `EINVAL` for `NULL`. |

When `ENABLE_TASK_ERRNO` is non-zero, [`errno`](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#errno) through `errno_location()` resolves to the current task's `task_errno` after scheduling starts and the shared boot slot before that. When the option is zero, all callers use the shared boot slot.

</details>
