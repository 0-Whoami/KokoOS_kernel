# Scheduler & Synchronization

This document specifies the task scheduler (`include/sched.h`, `src/sched.c`) and POSIX synchronization layer (`include/pthread.h`, `src/pthread.c`).

---

## 1. O(1) Priority Bitmap Scheduler (`src/sched.c`)

- **Priority range**: `0` is the **highest** priority; `MAX_PRIORITIES - 1` is reserved for the idle task (slot `0`).
- **Ready bitmap**: `ready_mask` is a 32-bit word where bit `p` indicates at least one `TASK_READY` task at priority `p`. `arch_count_trailing_zeros32(ready_mask)` finds the highest-priority non-empty queue in a single instruction (`rbit`/`clz` on ARMv7E-M, `tzcnt`/`bsf` on x86_64).
- **Task states (`task_state_t`)**: `TASK_UNUSED`, `TASK_READY`, `TASK_RUNNING`, `TASK_BLOCKED`, `TASK_SLEEPING`, `TASK_DEAD`.
- **Round-robin (`SCHED_ROUND_ROBIN=1`)**: The currently running task is dequeued from its ready list; on yield or tick preemption, it is appended to the tail of its priority queue.
- **Tickless sleep**: Sleeping tasks sit in a sorted delta list (`sleep_head`). When the idle task runs, it computes `wait_ticks` until the next wake deadline and passes it to `arch_idle_sleep(wait_ticks)`.

### Core Scheduler API (`include/sched.h`)

| Function | Behavior |
|----------|----------|
| `sched_init()` | Initializes `tasks[MAX_TASKS]` and creates the idle task at slot `0`. |
| `sched_start()` | Starts the highest-priority ready task (returns on host once all user tasks exit). |
| `sched_task_create(...)` | Allocates a `task_t` slot, initializes its stack via `arch_stack_init()`, and readies it. Returns `0` or positive `errno`. |
| `sched_task_exit(val)` | Marks the calling task `TASK_DEAD` (or reclaims immediately if detached) and wakes any joiner. |
| `sched_task_join(id, out)` / `sched_task_detach(id)` | Joins or detaches task `id`. |
| `sched_yield()` / `sched_sleep_ticks(ticks)` | Yields CPU or sleeps for at least `ticks` OS ticks. |
| `sched_wait_enqueue(head, tail, key)` | Blocks current task on a wait queue (caller must hold `arch_irq_lock()`). |
| `sched_wait_wake_one(head, tail)` / `sched_wait_wake_all(head, tail)` | Wakes one or all tasks from a wait queue. |
| `sched_set_priority(task, prio)` | Adjusts task priority (used for mutex priority inheritance). |

---

## 2. POSIX Threads, Mutexes & Condvars (`include/pthread.h`, `src/pthread.c`)

- **`pthread_t`** is a `uint16_t` index into `tasks[MAX_TASKS]`. All `pthread_*` functions return `0` on success or a **positive** `errno` code (`EINVAL`, `ENOMEM`, `EBUSY`, `EPERM`, `EAGAIN`, `ETIMEDOUT`).
- **Mutexes**: `pthread_mutex_lock`, `pthread_mutex_trylock`, `pthread_mutex_unlock`. When `MUTEX_PRIORITY_INHERIT=1`, a lower-priority owner temporarily inherits the priority of higher-priority waiters until unlock.
- **Condition variables**: `pthread_cond_wait` atomically unlocks `mutex`, blocks on the condvar wait queue, and re-acquires `mutex` before returning.
- **Per-task `errno` (`include/errno.h`)**: `errno` resolves to `(*errno_location())`, backed by `task_t.task_errno`.
