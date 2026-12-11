# Scheduler & Synchronization

This document specifies the task scheduler (`include/sched.h`, `src/sched.c`) and POSIX synchronization layer (`include/pthread.h`, `src/pthread.c`).

### Mental Model

Every task, wait queue, and synchronization primitive communicates through **1-byte slot indices** (`uint8_t`, `TASK_NONE = 0xFFu`) into `task_slots[MAX_TASKS]`. Because queue links, mutex ownership, condvar wait queues, and joiners use `uint8_t` indices rather than pointers—and `task_t` overlaps `exit_value` with `wake_tick` in an anonymous `union`—`task_t` stays compact (20 bytes on 32-bit ARMv7E-M, 32 bytes on 64-bit host with join/errno/priority-inheritance enabled and `ENABLE_STACK_GUARD=0, HAS_MPU=0`; +4 bytes on 32-bit / +8 bytes on 64-bit when `ENABLE_STACK_GUARD || HAS_MPU`), `pthread_mutex_t` is 5 bytes, and `pthread_cond_t` is 2 bytes—while still supporting O(1) scheduling, O(1) bitmask slot allocation (`MAX_TASKS <= 32`), and priority inheritance.

---

## 1. Compact `task_t` & O(1) Priority Bitmap Scheduler (`include/sched.h`, `src/sched.c`)

- **Priority range**: `0` is the **highest** priority; `MAX_PRIORITIES - 1` (`IDLE_PRIORITY`) is reserved for the idle task (slot `0`).
- **Ready bitmap**: `ready_mask` is a 32-bit word where bit `p` (`0..MAX_PRIORITIES - 2`) indicates at least one `TASK_READY` user task at priority `p`. `idle_task` is kept out of `ready_mask` and selected directly when `ready_mask == 0u`. `arch_count_trailing_zeros32(ready_mask)` finds the highest-priority non-empty queue in a single instruction (`rbit`/`clz` on ARMv7E-M, `tzcnt`/`bsf` on x86_64) with at most one CTZ per reschedule.
- **Task states (`task_state_t`)**: `TASK_UNUSED` (`0`), `TASK_READY`, `TASK_RUNNING`, `TASK_BLOCKED`, `TASK_SLEEPING`, `TASK_DEAD`.
- **Internal flags (`uint8_t flags`)**: `TASK_FLAG_DETACHED` (`0x01u`), `TASK_FLAG_STATIC` (`0x02u`).
- **Round-robin (`SCHED_ROUND_ROBIN=1`, `SCHED_RR_TICKS`)**: The currently running task is dequeued from its ready list; on yield or every `SCHED_RR_TICKS` ticks when an equal-priority peer is ready, it is appended to the tail of its priority queue.
- **No-switch fast-path**: `sched_reschedule_locked()` returns immediately without touching ready queues if the running task remains strictly highest-priority.
- **Tickless sleep**: Sleeping tasks sit in a doubly-linked sorted list (`sleep_head` using `uint8_t` `next`/`prev` indices) ordered by ascending absolute `wake_tick` (`sched_tick_count + ticks`). `sched_tick_count` is shared across kernel and HAL. On `TARGET_HOST`, the idle task computes `wait_ticks` until the next wake deadline and passes it to `arch_idle_sleep(wait_ticks)`.

### `task_t` Layout (`include/sched.h`)

`entry`, `arg`, and `stack_bytes` are not stored in `task_t` (`arch_stack_init()` places `entry`, `arg`, and `on_exit = sched_task_exit` directly in the initial execution frame), `stack_base` is included only when `ENABLE_STACK_GUARD || HAS_MPU`, `stack_ptr` is fixed at offset `0` (`_Static_assert(offsetof(task_t, stack_ptr) == 0)` in `src/sched.c`) for the ARM `PendSV_Handler` inline fast-path, and `exit_value` (`TASK_DEAD`) overlaps `wake_tick` (`TASK_SLEEPING`) via an anonymous `union` when `ENABLE_TASK_JOIN=1`:

```c
#define TASK_NONE        0xFFu
#define TASK_STACK_ALIGN 16u /* 32u when HAS_MPU=1 */

typedef struct task {
    uint32_t     *stack_ptr;
#if ENABLE_STACK_GUARD || HAS_MPU
    void         *stack_base;
#endif
#if ENABLE_TASK_JOIN
    union {
        void     *exit_value;
        uint32_t  wake_tick;
    };
#else
    uint32_t      wake_tick;
#endif
#if ENABLE_TASK_ERRNO
    int           task_errno;
#endif
    uint8_t       id;
    uint8_t       priority;
#if MUTEX_PRIORITY_INHERIT
    uint8_t       base_priority;
#endif
    uint8_t       state;
    uint8_t       flags;
    uint8_t       next;
    uint8_t       prev;
#if ENABLE_TASK_JOIN
    uint8_t       joiner;
#endif
} task_t;
```

### Static Allocation Macros (`include/sched.h`)

- `TASK_STACK_ALIGN` — Required stack buffer alignment (`32u` when `HAS_MPU=1`, else `16u`).
- `TASK_STACK_DEFINE(name, bytes)` — Declares `uint8_t name[(bytes)] __attribute__((aligned(TASK_STACK_ALIGN)))`.
- `TASK_DEFINE(name, stack_bytes)` — Enforces `stack_bytes >= 512u` at compile time and defines `static task_t <name>_tcb` and `static TASK_STACK_DEFINE(<name>_stack, stack_bytes)` for `sched_task_create_static()`.

### Core Scheduler API (`include/sched.h`)

| Function | Signature / Behavior |
|----------|----------------------|
| `sched_init()` | `void sched_init(void)` — Clears `task_slots[MAX_TASKS]`, `dyn_tasks[]` (if `MAX_DYNAMIC_TASKS > 0`), and creates `idle_task` at slot `0` with `idle_stack[IDLE_STACK_SIZE]`. |
| `sched_start()` | `void sched_start(void)` — Starts the highest-priority ready task (returns on host once all user tasks exit). |
| `sched_task_create_static(...)` | `int sched_task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes, uint8_t priority, uint8_t detached, void *(*entry)(void *), void *arg, uint16_t *out_id)` — Validates `tcb`, `stack_addr` (plus 32-byte alignment when `HAS_MPU=1`), `stack_bytes >= 512`, `entry`, `priority < MAX_PRIORITIES - 1` (`EINVAL`), allocates a slot in `task_slots[]` (`EAGAIN` if full), sets `TASK_FLAG_STATIC`, initializes stack, and readies task. |
| `sched_task_create(...)` | `int sched_task_create(uint16_t *out_id, void *stack_addr, size_t stack_bytes, uint8_t priority, uint8_t detached, void *(*entry)(void *), void *arg)` — Allocates from `dyn_tasks[MAX_DYNAMIC_TASKS]` (and `default_stacks[dyn_idx]` if `stack_addr == NULL`; validates `stack_bytes >= 512` and 32-byte alignment when `HAS_MPU=1` and `stack_addr != NULL`). Returns `EAGAIN` immediately when `MAX_DYNAMIC_TASKS == 0`. |
| `sched_task(id)` | `task_t *sched_task(uint8_t id)` — Returns `task_slots[id]` if `id < MAX_TASKS`, else `NULL`. |
| `sched_current()` | `static inline task_t *sched_current(void)` — Returns `sched_current_task` (`NULL` before `sched_start()`). |
| `sched_task_exit(val)` | `_Noreturn void sched_task_exit(void *exit_value)` — Reclaims slot immediately if `TASK_FLAG_DETACHED` (or `ENABLE_TASK_JOIN=0`), else stores `exit_value`, marks `TASK_DEAD`, and wakes `joiner`. |
| `sched_task_join(id, out)` | `int sched_task_join(uint16_t id, void **out_value)` — Joins non-detached task `id` and frees its slot (returns `ENOSYS` when `ENABLE_TASK_JOIN=0`, `EINVAL` on invalid/detached/duplicate join). |
| `sched_task_detach(id)` | `int sched_task_detach(uint16_t id)` — Marks task `id` detached (or reclaims slot immediately if already `TASK_DEAD` and `ENABLE_TASK_JOIN=1`; returns `EBUSY` if a joiner is already waiting). |
| `sched_yield()` / `sched_sleep_ticks(ticks)` | Yields CPU or inserts task into ascending absolute `wake_tick`-sorted `sleep_head` list (`ticks == 0` yields). |
| `sched_wait_enqueue(head, tail, key)` | `void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key)` — Blocks current task on a `uint8_t`-indexed wait queue and releases `irq_key` (caller must hold `arch_irq_lock()`). |
| `sched_wait_wake_one` / `sched_wait_wake_one_nosched` / `sched_wait_wake_all` | `int sched_wait_wake_one(uint8_t *head, uint8_t *tail)` / `int sched_wait_wake_one_nosched(...)` / `int sched_wait_wake_all(...)` — Wakes one (with or without immediate reschedule) or all waiting tasks and reschedules if a higher-priority task becomes ready. |
| `sched_set_priority(task, prio)` | `void sched_set_priority(task_t *task, uint8_t priority)` — Adjusts task priority (used for mutex priority inheritance). |
| `arch_prepare_next_task(sp)` | `uint32_t *arch_prepare_next_task(uint32_t *current_sp)` — Saves `current_sp`, promotes `sched_pending_next_task`, updates MPU region 7 (`#if HAS_MPU && TARGET_ARMV7EM`), checks stack canary (`#if ENABLE_STACK_GUARD`), and returns incoming `stack_ptr`. |
| `sched_on_stack_overflow(task)` | `void sched_on_stack_overflow(task_t *task)` — (`#if ENABLE_STACK_GUARD`) Weak hook invoked on canary failure (`__builtin_trap()` on `TARGET_HOST`, `arch_stop_scheduler()` otherwise). |

---

## 2. Compact POSIX Threads, Mutexes & Condvars (`include/pthread.h`, `src/pthread.c`)

- **`pthread_t`**: `uint16_t` holding the `task_slots[]` slot index (`1..MAX_TASKS-1` for user tasks). All `pthread_*` functions return `0` on success or a **positive** `errno` code (`EINVAL`, `EBUSY`, `EPERM`, `EAGAIN`, `ENOSYS`).
- **Compact `pthread_mutex_t` (5 bytes)**:
  ```c
  typedef struct {
      uint8_t owner;
      uint8_t wait_head;
      uint8_t wait_tail;
      uint8_t locked;
      uint8_t type;
  } pthread_mutex_t;

  #define PTHREAD_MUTEX_INITIALIZER { 0xFFu, 0xFFu, 0xFFu, 0u, 0u }
  #define MUTEX_DEFINE(name) pthread_mutex_t name = PTHREAD_MUTEX_INITIALIZER
  ```
  When `MUTEX_PRIORITY_INHERIT=1`, `pthread_mutex_lock()` temporarily boosts a lower-priority owner to the waiter's priority and `pthread_mutex_unlock()` restores `base_priority`.
- **Compact `pthread_cond_t` (2 bytes, gated by `ENABLE_CONDVAR=1`)**:
  ```c
  typedef struct {
      uint8_t wait_head;
      uint8_t wait_tail;
  } pthread_cond_t;

  #define PTHREAD_COND_INITIALIZER { 0xFFu, 0xFFu }
  #define COND_DEFINE(name) pthread_cond_t name = PTHREAD_COND_INITIALIZER
  ```
  `pthread_cond_wait()` atomically unlocks `mutex`, blocks on the condvar wait queue, and re-acquires `mutex` before returning.
- **Per-task `errno` (`include/errno.h`)**: `errno` expands to `(*errno_location())`, pointing to `current_task->task_errno` when `ENABLE_TASK_ERRNO=1` (or `&boot_errno` before `sched_start()` / when `ENABLE_TASK_ERRNO=0`).
