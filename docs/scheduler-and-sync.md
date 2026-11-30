# Scheduler & Synchronization

## O(1) Priority Bitmap Scheduler (`src/sched.c`)

- Supports up to `MAX_PRIORITIES` levels (`<= 32`, verified by `_Static_assert`). Priority `0` is highest; `MAX_PRIORITIES - 1` is reserved for the idle task (slot `0`).
- `ready_mask` tracks non-empty priority queues in a single 32-bit word. `arch_count_trailing_zeros32(ready_mask)` selects the highest ready priority in one instruction (`rbit`/`clz` on ARM, `tzcnt`/`bsf` on x86_64).
- Active running tasks sit off their ready list; on yield or tick preemption, they append to the tail of their priority list for automatic O(1) round-robin ordering.
- Sleeping tasks sit in a sorted tickless delta list (`sleep_head`), enabling `idle_entry` to compute the exact `wait_ticks` window before calling `arch_idle_sleep(wait_ticks)`.

## POSIX Threading & Sync (`include/pthread.h`, `src/pthread.c`)

- `pthread_t` is a lightweight `uint16_t` index into the static `tasks[MAX_TASKS]` pool (zero `malloc`).
- `pthread_mutex_lock` / `pthread_mutex_unlock` support priority inheritance when `MUTEX_PRIORITY_INHERIT=1`.
- `pthread_cond_wait` atomically releases the mutex and blocks on the condition queue, re-acquiring the mutex on wakeup.
- `errno` resolves per task (`*errno_location()`).
