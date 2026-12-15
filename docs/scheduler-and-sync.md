# Scheduler and synchronization

This chapter documents the native kernel implementation across
`kernel/src/sched.c`, `kernel/src/sched_internal.h`, and optional
`kernel/modules/` (`sync.c`, `dyn_task.c`, `task_join.c`, `task_errno.c`,
`stack_guard.c`, `periodic_tick.c`).

## Priority and tickless deadline scheduling

The scheduler maintains one FIFO ready queue per user priority
(`0..MAX_PRIORITIES - 2`) and a 32-bit `sched_ready_mask` bitmap for O(1)
highest-priority selection.

Deadlines are stored as 64-bit `COUNTER_HZ` counter timestamps in
`task_t::deadline` and sorted ascending in `sleep_head` via `timer_next` /
`timer_prev`, eliminating 32-bit `2^31` modular overflow hazards.

`sched_rearm_deadline_locked()` selects the earliest of:

- the head of `sleep_head` (sleepers and timed waits); and
- `rr_deadline` when `SCHED_ROUND_ROBIN` is enabled, the running task is not
  idle, and at least one equal-priority peer is present in `sched_ready_head[]`.

When neither exists, `arch_deadline_disable()` disarms the hardware compare so
idle enters deep wait with zero periodic wakeups. On timer expiry,
`sched_timer_isr()` wakes all overdue entries (`deadline <= now`), expires
timed waits with `K_ETIMEDOUT`, rotates round-robin if active, reschedules,
and re-arms the next earliest deadline.

## Task lifecycle and optional modules

- `task_create_static()` (`kernel/src/sched.c`) uses caller-owned `task_t` and
  `TASK_STACK_ALIGN`-aligned stack storage.
- `task_create()` (`kernel/modules/dyn_task.c`) allocates from `dyn_tasks[]`
  when `ENABLE_DYN_TASK == 1`, returning `K_ENOSYS` when omitted.
- `task_join()` and `task_detach()` (`kernel/modules/task_join.c`) manage
  `TASK_DEAD` exit-value retention when `ENABLE_TASK_JOIN == 1`.
- `task_errno_ptr()` (`kernel/modules/task_errno.c`) provides per-task error
  storage when `ENABLE_TASK_ERRNO == 1`.
- `sched_set_overflow_handler()` (`kernel/modules/stack_guard.c`) dispatches
  stack canary or MPU violations when `ENABLE_STACK_GUARD == 1`.

## Synchronization (`kernel/modules/sync.c`)

`mutex_t` and `cond_t` (`kernel/include/kernel_sync.h`) use native status codes
(`K_OK`, `K_EINVAL`, `K_EBUSY`, `K_EPERM`, `K_ETIMEDOUT`) defined in
`kernel/include/kernel_status.h`.

When `MUTEX_PRIORITY_INHERIT == 1`, each task tracks an intrusive list of owned
mutexes (`task_t::held_mutexes` and `mutex_t::next_held`). Releasing a mutex
recomputes the owner's effective priority as the highest priority among
`base_priority` and all waiters still queued on remaining held mutexes.

`cond_wait_timeout_us()` atomically releases the mutex, enters both the
condition wait queue (`next`/`prev`) and the deadline queue
(`timer_next`/`timer_prev`), and returns `K_OK` if signaled before the deadline
or `K_ETIMEDOUT` if the deadline expired first.
