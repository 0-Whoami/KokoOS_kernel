/**
 * @file kernel/src/sched.c
 * @brief Core priority-preemptive tickless deadline scheduler and task storage.
 */

#include "sched_internal.h"
#include <kernel/critical.h>
#include <kernel/internal/arch.h>
#include <kernel/waitq.h>

_Static_assert(offsetof(task_t, stack_ptr) == 0,
               "stack_ptr must be the first member of task_t");

/** @brief Table of active TCB pointers indexed by slot ID (`0..MAX_TASKS-1`; `0` = idle). */
task_t *sched_slots[MAX_TASKS];
/** @brief Static TCB for the system idle task (slot `0`, `IDLE_PRIORITY`). */
task_t sched_idle_task;
/** @brief Aligned stack buffer for the idle task. */
static uint8_t idle_stack[IDLE_STACK_SIZE] __attribute__((aligned(TASK_STACK_ALIGN)));

/** @brief Priority bitmap where bit `p` is 1 iff `sched_ready_head[p] != TASK_NONE`. */
uint32_t sched_ready_mask;
/** @brief Per-priority FIFO ready-queue head slot indices. */
uint8_t sched_ready_head[MAX_PRIORITIES - 1];
/** @brief Per-priority FIFO ready-queue tail slot indices. */
static uint8_t ready_tail[MAX_PRIORITIES - 1];

/** @brief Head slot index of the ascending deadline queue (`TASK_NONE` when empty). */
static uint8_t sleep_head;

/** @brief Currently executing task TCB (`NULL` before sched_start()). */
task_t *sched_current_task;
/** @brief Task TCB queued for deferred PendSV switch (`NULL` on host or when none pending). */
task_t *sched_pending_next_task;
/** @brief Number of live user tasks (`0..MAX_TASKS-1`, excluding idle). */
static uint16_t active_user_tasks;

#if MAX_TASKS <= 32
/** @brief Bitmask of free user task slots (`1..MAX_TASKS-1`; 1 = free). */
static uint32_t free_slots_mask;
#endif

/** @brief Registered optional idle enter/exit callbacks (invoked unlocked around sleep). */
static sched_idle_hook_t idle_enter_hook;
static sched_idle_hook_t idle_exit_hook;

/** @brief Cached currently programmed hardware deadline state (avoids redundant MMIO). */
static tick_t  armed_deadline;
static uint8_t armed_valid;

#if RR_SLICE_US > 0
/** @brief Compiled round-robin slice length in `COUNTER_HZ` ticks (`>= 1`). */
#define RR_SLICE_TICKS_U64 \
    ((((uint64_t)RR_SLICE_US * TICKS_PER_US) > 0ULL) \
         ? ((uint64_t)RR_SLICE_US * TICKS_PER_US)    \
         : 1ULL)

_Static_assert(RR_SLICE_TICKS_U64 <= (uint64_t)TICK_MAX_DELAY,
               "RR_SLICE_US exceeds TICK_MAX_DELAY");

#define RR_SLICE_TICKS ((tick_t)RR_SLICE_TICKS_U64)

static tick_t  rr_deadline;
static uint8_t rr_active;
#endif

/**
 * @brief Appends @p task to the tail of doubly linked queue `[head, tail]`.
 */
static void list_append(uint8_t *head, uint8_t *tail, task_t *task)
{
    KERNEL_ASSERT(task != NULL);
    KERNEL_ASSERT(task->id < MAX_TASKS);
    KERNEL_ASSERT(task->next == TASK_NONE && task->prev == TASK_NONE);
    uint8_t id       = task->id;
    uint8_t old_tail = *tail;
    task->next       = TASK_NONE;
    task->prev       = old_tail;
    if (old_tail != TASK_NONE) {
        sched_slots[old_tail]->next = id;
    } else {
        *head = id;
    }
    *tail = id;
}

/**
 * @brief Unlinks @p task from doubly linked queue `[head, tail]`.
 */
static void list_remove(uint8_t *head, uint8_t *tail, task_t *task)
{
    if (task->prev != TASK_NONE) {
        sched_slots[task->prev]->next = task->next;
    } else {
        *head = task->next;
    }
    if (task->next != TASK_NONE) {
        sched_slots[task->next]->prev = task->prev;
    } else {
        *tail = task->prev;
    }
    task->next = TASK_NONE;
    task->prev = TASK_NONE;
}

void sched_ready_enqueue(task_t *task)
{
    KERNEL_ASSERT(task->priority < IDLE_PRIORITY);
    uint8_t prio = task->priority;
    list_append(&sched_ready_head[prio], &ready_tail[prio], task);
    sched_ready_mask |= (1u << prio);
}

void sched_ready_dequeue(task_t *task)
{
    uint8_t prio = task->priority;
    list_remove(&sched_ready_head[prio], &ready_tail[prio], task);
    if (sched_ready_head[prio] == TASK_NONE) {
        sched_ready_mask &= ~(1u << prio);
    }
}

/**
 * @brief Returns non-zero if wrap-safe modular timestamp @p a precedes @p b.
 */
static inline int deadline_before(tick_t a, tick_t b)
{
    return (stick_t)(a - b) < 0;
}

/**
 * @brief Inserts @p task into the ascending deadline queue using `timer_next`/`timer_prev`.
 */
static void deadline_insert(task_t *task, tick_t abs_tick)
{
    uint8_t id       = task->id;
    task->deadline   = abs_tick;
    task->timer_prev = TASK_NONE;
    task->timer_next = TASK_NONE;

    if (sleep_head == TASK_NONE ||
        deadline_before(abs_tick, sched_slots[sleep_head]->deadline)) {
        task->timer_next = sleep_head;
        if (sleep_head != TASK_NONE) {
            sched_slots[sleep_head]->timer_prev = id;
        }
        sleep_head = id;
        return;
    }

    task_t *cur = sched_slots[sleep_head];
    while (cur->timer_next != TASK_NONE &&
           !deadline_before(abs_tick, sched_slots[cur->timer_next]->deadline)) {
        cur = sched_slots[cur->timer_next];
    }
    task->timer_next = cur->timer_next;
    task->timer_prev = cur->id;
    if (cur->timer_next != TASK_NONE) {
        sched_slots[cur->timer_next]->timer_prev = id;
    }
    cur->timer_next = id;
}

/**
 * @brief Removes @p task from the deadline queue.
 */
static void deadline_remove(task_t *task)
{
    if (task->timer_prev != TASK_NONE) {
        sched_slots[task->timer_prev]->timer_next = task->timer_next;
    } else if (sleep_head == task->id) {
        sleep_head = task->timer_next;
    }
    if (task->timer_next != TASK_NONE) {
        sched_slots[task->timer_next]->timer_prev = task->timer_prev;
    }
    task->timer_next = TASK_NONE;
    task->timer_prev = TASK_NONE;
}

static void rearm_deadline_locked(uint8_t have_now, tick_t now)
{
    int    has_sleep = (sleep_head != TASK_NONE);
    tick_t earliest  = has_sleep ? sched_slots[sleep_head]->deadline : (tick_t)0;

#if RR_SLICE_US > 0
    task_t *cur = sched_current_task;
    if (cur && cur != &sched_idle_task && cur->state == TASK_RUNNING &&
        sched_ready_head[cur->priority] != TASK_NONE) {
        if (!rr_active) {
            if (!have_now) {
                now = arch_counter_read();
            }
            rr_active   = 1u;
            rr_deadline = (tick_t)(now + RR_SLICE_TICKS);
        }
        if (!has_sleep || deadline_before(rr_deadline, earliest)) {
            earliest  = rr_deadline;
            has_sleep = 1;
        }
    } else {
        rr_active = 0u;
    }
#else
    (void)have_now;
    (void)now;
#endif

    if (!has_sleep) {
        if (armed_valid) {
            arch_deadline_disable();
            armed_valid = 0u;
        }
        return;
    }

    if (!armed_valid || earliest != armed_deadline) {
        armed_deadline = earliest;
        armed_valid    = 1u;
        arch_deadline_set(earliest);
    }
}

void sched_rearm_deadline_locked(tick_t now)
{
    rearm_deadline_locked(1u, now);
}

void sched_deadline_sync_locked(tick_t now)
{
    while (sleep_head != TASK_NONE &&
           !deadline_before(now, sched_slots[sleep_head]->deadline)) {
        task_t *task = sched_slots[sleep_head];
        sleep_head   = task->timer_next;
        if (sleep_head != TASK_NONE) {
            sched_slots[sleep_head]->timer_prev = TASK_NONE;
        }
        task->timer_next = TASK_NONE;
        task->timer_prev = TASK_NONE;

        if (task->flags & TASK_FLAG_TIMED) {
            task->flags &= (uint8_t)~TASK_FLAG_TIMED;
            if (task->wait_head && task->wait_tail) {
                list_remove(task->wait_head, task->wait_tail, task);
            }
            task->wait_head = NULL;
            task->wait_tail = NULL;
            task->wait_rc   = -ETIMEDOUT;
        }
        task->state = TASK_READY;
        sched_ready_enqueue(task);
    }
}

static void switch_to_locked(task_t *prev, task_t *next)
{
    next->state = TASK_RUNNING;
    if (next == prev) {
        return;
    }

#if RR_SLICE_US > 0
    rr_active = 0u;
#endif

#if TARGET_HOST
    sched_current_task = next;
    arch_switch_context(&prev->stack_ptr, next->stack_ptr);
#else
    sched_pending_next_task = next;
    arch_yield();
#endif
}

void sched_rotate_rr_locked(void)
{
#if RR_SLICE_US > 0
    task_t *prev = sched_current_task;
    if (!prev || prev == &sched_idle_task || prev->state != TASK_RUNNING) {
        return;
    }
    uint8_t prio = prev->priority;
    if (sched_ready_head[prio] == TASK_NONE) {
        return;
    }
    prev->state = TASK_READY;
    sched_ready_enqueue(prev);
    task_t *next = sched_slots[sched_ready_head[prio]];
    sched_ready_dequeue(next);
    switch_to_locked(prev, next);
#endif
}

static void reschedule_with_now_locked(uint8_t have_now, tick_t now)
{
    if (sleep_head != TASK_NONE) {
        if (!have_now) {
            now      = arch_counter_read();
            have_now = 1u;
        }
        sched_deadline_sync_locked(now);
    }

    task_t *prev = sched_current_task;
    if (!prev) {
        return;
    }

#if ENABLE_STACK_GUARD && TARGET_HOST
    if (!arch_stack_guard_check(prev->stack_base, prev->stack_ptr)) {
        sched_overflow_notify(prev);
    }
#endif

    if (sched_ready_mask == 0u) {
        if (prev->state != TASK_RUNNING) {
            switch_to_locked(prev, &sched_idle_task);
        }
        rearm_deadline_locked(have_now, now);
        return;
    }

    uint32_t prio = arch_count_trailing_zeros32(sched_ready_mask);
    if (prev->state == TASK_RUNNING) {
        if (prio
#if RR_SLICE_US > 0
                >
#else
                >=
#endif
                prev->priority) {
            rearm_deadline_locked(have_now, now);
            return;
        }
        prev->state = TASK_READY;
        if (prev != &sched_idle_task) {
            sched_ready_enqueue(prev);
        }
    }

    task_t *next = sched_slots[sched_ready_head[prio]];
    sched_ready_dequeue(next);
    switch_to_locked(prev, next);
    rearm_deadline_locked(have_now, now);
}

void sched_reschedule_locked(void)
{
    reschedule_with_now_locked(0u, (tick_t)0);
}

static void *idle_entry(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t key = arch_irq_lock();
        if (sleep_head != TASK_NONE) {
            sched_deadline_sync_locked(arch_counter_read());
        }

#if TARGET_HOST
        if (active_user_tasks == 0u && sleep_head == TASK_NONE) {
            sched_current_task       = NULL;
            sched_pending_next_task  = NULL;
            sched_idle_task.state    = TASK_READY;
            arch_irq_unlock(key);
            arch_stop_scheduler();
        }
#endif

        if (sched_ready_mask != 0u) {
            reschedule_with_now_locked(0u, (tick_t)0);
            arch_irq_unlock(key);
            continue;
        }

        if (idle_enter_hook) {
            arch_irq_unlock(key);
            idle_enter_hook();
            key = arch_irq_lock();
            if (sleep_head != TASK_NONE) {
                sched_deadline_sync_locked(arch_counter_read());
            }
            if (sched_ready_mask != 0u) {
                reschedule_with_now_locked(0u, (tick_t)0);
                arch_irq_unlock(key);
                if (idle_exit_hook) {
                    idle_exit_hook();
                }
                continue;
            }
        }

        rearm_deadline_locked(0u, (tick_t)0);
        if (sched_ready_mask != 0u || arch_deadline_pending()) {
            uint8_t have_now = 0u;
            tick_t  now      = (tick_t)0;
            if (sleep_head != TASK_NONE) {
                now      = arch_counter_read();
                have_now = 1u;
                sched_deadline_sync_locked(now);
            }
            if (sched_ready_mask != 0u) {
                reschedule_with_now_locked(have_now, now);
            }
            arch_irq_unlock(key);
            if (idle_enter_hook && idle_exit_hook) {
                idle_exit_hook();
            }
            continue;
        }

        arch_idle_wait();
        armed_valid = 0u;
        if (idle_exit_hook) {
            arch_irq_unlock(key);
            idle_exit_hook();
            key = arch_irq_lock();
        }
        sched_deadline_sync_locked(arch_counter_read());
        if (sched_ready_mask != 0u) {
            sched_reschedule_locked();
        }
        arch_irq_unlock(key);
    }
    return NULL;
}

uint8_t sched_alloc_slot(void)
{
#if MAX_TASKS <= 32
    if (free_slots_mask == 0u) {
        return TASK_NONE;
    }
    uint8_t slot = (uint8_t)arch_count_trailing_zeros32(free_slots_mask);
    free_slots_mask &= ~(1u << slot);
    return slot;
#else
    for (uint8_t i = 1; i < MAX_TASKS; i++) {
        if (sched_slots[i] == NULL) {
            return i;
        }
    }
    return TASK_NONE;
#endif
}

void sched_free_slot_only(task_t *t)
{
    uint8_t id      = t->id;
    sched_slots[id] = NULL;
    t->state        = TASK_UNUSED;
#if MAX_TASKS <= 32
    free_slots_mask |= (1u << id);
#endif
}

void sched_free_slot_and_tcb(task_t *t)
{
    sched_free_slot_only(t);
#if ENABLE_DYN_TASK
    if (!(t->flags & TASK_FLAG_STATIC)) {
        sched_dyn_free(t);
    }
#endif
}

static void task_setup(task_t *tcb, uint8_t slot_id,
                       void *stack_addr, size_t stack_bytes,
                       uint8_t priority, uint8_t flags,
                       void *(*entry)(void *), void *arg)
{
    sched_slots[slot_id] = tcb;
    tcb->id              = slot_id;
    tcb->deadline        = (tick_t)0;
#if ENABLE_TASK_JOIN
    tcb->exit_value      = NULL;
    tcb->joiner          = TASK_NONE;
#endif
#if ENABLE_TASK_ERRNO
    tcb->task_errno      = 0;
#endif
#if ENABLE_SYNC && MUTEX_PRIORITY_INHERIT
    tcb->held_mutexes    = NULL;
#endif
    tcb->priority        = priority;
#if MUTEX_PRIORITY_INHERIT
    tcb->base_priority   = priority;
#endif
    tcb->flags           = flags;
    tcb->next            = TASK_NONE;
    tcb->prev            = TASK_NONE;
    tcb->timer_next      = TASK_NONE;
    tcb->timer_prev      = TASK_NONE;
    tcb->wait_head       = NULL;
    tcb->wait_tail       = NULL;
    tcb->wait_rc         = EOK;
#if ENABLE_STACK_GUARD || HAS_MPU
    tcb->stack_base      = stack_addr;
#endif
    tcb->stack_ptr       = arch_stack_init(stack_addr, stack_bytes,
                                           entry, arg,
                                           (void (*)(void *))task_exit);
#if ENABLE_STACK_GUARD
    arch_stack_guard_init(stack_addr, stack_bytes);
#endif
    tcb->state           = TASK_READY;
}

void sched_task_init_and_schedule(task_t *tcb, uint8_t slot_id,
                                  void *stack_addr, size_t stack_bytes,
                                  uint8_t priority, uint8_t flags,
                                  void *(*entry)(void *), void *arg,
                                  task_id_t *out_id)
{
    task_setup(tcb, slot_id, stack_addr, stack_bytes, priority, flags, entry, arg);
    active_user_tasks++;
    sched_ready_enqueue(tcb);

    if (out_id) {
        *out_id = slot_id;
    }

    if (sched_current_task && tcb->priority < sched_current_task->priority) {
        reschedule_with_now_locked(0u, (tick_t)0);
    } else if (sched_current_task) {
        rearm_deadline_locked(0u, (tick_t)0);
    }
}

void sched_set_idle_hooks(sched_idle_hook_t on_enter, sched_idle_hook_t on_exit)
{
    uint32_t key    = arch_irq_lock();
    idle_enter_hook = on_enter;
    idle_exit_hook  = on_exit;
    arch_irq_unlock(key);
}

void sched_init(void)
{
    arch_init();
    sched_ready_mask        = 0u;
    sleep_head              = TASK_NONE;
    sched_current_task      = NULL;
    sched_pending_next_task = NULL;
    active_user_tasks       = 0u;
    armed_deadline          = (tick_t)0;
    armed_valid             = 0u;
    idle_enter_hook         = NULL;
    idle_exit_hook          = NULL;
#if RR_SLICE_US > 0
    rr_deadline = (tick_t)0;
    rr_active   = 0u;
#endif
#if ENABLE_TASK_ERRNO
    sched_boot_errno = 0;
#endif
#if MAX_TASKS <= 32
    free_slots_mask = (0xFFFFFFFFu >> (32u - MAX_TASKS)) & ~1u;
#endif

    for (uint16_t i = 0; i < MAX_PRIORITIES - 1; i++) {
        sched_ready_head[i] = TASK_NONE;
        ready_tail[i]       = TASK_NONE;
    }
    for (uint16_t i = 0; i < MAX_TASKS; i++) {
        sched_slots[i] = NULL;
    }

#if ENABLE_DYN_TASK
    sched_dyn_init();
#endif

    task_setup(&sched_idle_task, 0u, idle_stack, IDLE_STACK_SIZE, IDLE_PRIORITY,
               TASK_FLAG_DETACHED | TASK_FLAG_STATIC, idle_entry, NULL);
}

void sched_start(void)
{
    uint32_t key = arch_irq_lock();
#if TARGET_HOST
    /* Re-initialize idle fiber so multiple sched_start() runs never resume stale ucontext frames. */
    task_setup(&sched_idle_task, 0u, idle_stack, IDLE_STACK_SIZE, IDLE_PRIORITY,
               TASK_FLAG_DETACHED | TASK_FLAG_STATIC, idle_entry, NULL);
#endif
    task_t *first = &sched_idle_task;
    if (sched_ready_mask != 0u) {
        uint32_t prio = arch_count_trailing_zeros32(sched_ready_mask);
        first         = sched_slots[sched_ready_head[prio]];
        sched_ready_dequeue(first);
    }
    first->state       = TASK_RUNNING;
    sched_current_task = first;
#if HAS_MPU && TARGET_ARMV7EM
    arch_mpu_set_stack_guard(first->stack_base);
#endif
    rearm_deadline_locked(0u, (tick_t)0);
    arch_irq_unlock(key);

    arch_start_first_task(first->stack_ptr);
}

int task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes,
                       uint8_t priority, uint8_t detached,
                       void *(*entry)(void *), void *arg, task_id_t *out_id)
{
    if (!tcb || !stack_addr || stack_bytes < 512u || !entry || priority >= IDLE_PRIORITY ||
        (((uintptr_t)stack_addr & (TASK_STACK_ALIGN - 1u)) != 0u)) {
        return -EINVAL;
    }

    uint32_t key     = arch_irq_lock();
    uint8_t  slot_id = sched_alloc_slot();
    if (slot_id == TASK_NONE) {
        arch_irq_unlock(key);
        return -EAGAIN;
    }

    uint8_t flags = (uint8_t)(TASK_FLAG_STATIC | (detached ? TASK_FLAG_DETACHED : 0u));
    sched_task_init_and_schedule(tcb, slot_id, stack_addr, stack_bytes, priority,
                                 flags, entry, arg, out_id);
    arch_irq_unlock(key);
    return EOK;
}

_Noreturn void task_exit(void *exit_value)
{
    uint32_t key  = arch_irq_lock();
    task_t  *self = sched_current_task;
    active_user_tasks--;

#if ENABLE_TASK_JOIN
    sched_join_on_exit(self, exit_value);
#else
    (void)exit_value;
    sched_free_slot_and_tcb(self);
#endif

    sched_reschedule_locked();
    arch_irq_unlock(key);
    for (;;) {
        key = arch_irq_lock();
        arch_idle_wait();
        arch_irq_unlock(key);
    }
}

uint32_t critical_enter(void)
{
    return arch_irq_lock();
}

void critical_exit(uint32_t key)
{
    arch_irq_unlock(key);
}

task_id_t task_self(void)
{
    return sched_current_task ? sched_current_task->id : 0u;
}

void task_yield(void)
{
    uint32_t key = arch_irq_lock();
    sched_reschedule_locked();
    arch_irq_unlock(key);
}

tick_t time_now(void)
{
    return arch_counter_read();
}

#if COUNTER_BITS == 64
uint64_t time_now_us(void)
{
#if TICKS_PER_US == 1ULL
    return arch_counter_read();
#else
    return arch_counter_read() / (uint64_t)TICKS_PER_US;
#endif
}
#endif

static inline int us_to_ticks_u64(uint64_t us, uint64_t *out_ticks)
{
#if TICKS_PER_US == 1ULL
    *out_ticks = us;
    return EOK;
#else
    if (us > UINT64_MAX / TICKS_PER_US) {
        return -EOVERFLOW;
    }
    *out_ticks = us * TICKS_PER_US;
    return EOK;
#endif
}

int time_us_to_ticks(uint64_t us, tick_t *out_ticks)
{
    if (!out_ticks) {
        return -EINVAL;
    }
    uint64_t ticks = 0ULL;
    int      rc    = us_to_ticks_u64(us, &ticks);
    if (rc != EOK || ticks > (uint64_t)TICK_MAX_DELAY) {
        return -EOVERFLOW;
    }
    *out_ticks = (tick_t)ticks;
    return EOK;
}

static void sleep_until_locked(tick_t now, tick_t abs_tick)
{
    if (!deadline_before(now, abs_tick)) {
        reschedule_with_now_locked(1u, now);
        return;
    }
    task_t *self = sched_current_task;
    self->state  = TASK_SLEEPING;
    deadline_insert(self, abs_tick);
    reschedule_with_now_locked(1u, now);
}

void task_sleep_until(tick_t abs_tick)
{
    uint32_t key = arch_irq_lock();
    tick_t   now = arch_counter_read();
    sleep_until_locked(now, abs_tick);
    arch_irq_unlock(key);
}

int task_sleep_ticks(tick_t ticks)
{
    if (ticks == (tick_t)0) {
        task_yield();
        return EOK;
    }
    if (ticks > TICK_MAX_DELAY) {
        return -EOVERFLOW;
    }
    uint32_t key = arch_irq_lock();
    tick_t   now = arch_counter_read();
    sleep_until_locked(now, (tick_t)(now + ticks));
    arch_irq_unlock(key);
    return EOK;
}

int task_sleep_us(uint64_t us)
{
    if (us == 0ULL) {
        task_yield();
        return EOK;
    }
    uint64_t rem = 0ULL;
    int      rc  = us_to_ticks_u64(us, &rem);
    if (rc != EOK) {
        return rc;
    }
    while (rem > (uint64_t)TICK_MAX_DELAY) {
        (void)task_sleep_ticks(TICK_MAX_DELAY);
        rem -= (uint64_t)TICK_MAX_DELAY;
    }
    return task_sleep_ticks((tick_t)rem);
}

task_t *sched_task(uint8_t id)
{
    return (id < MAX_TASKS) ? sched_slots[id] : NULL;
}

void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key)
{
    task_t *self    = sched_current_task;
    self->wait_rc   = EOK;
    self->wait_head = NULL;
    self->wait_tail = NULL;
    list_append(head, tail, self);
    self->state = TASK_BLOCKED;
    sched_reschedule_locked();
    arch_irq_unlock(irq_key);
}

int sched_wait_enqueue_until_now(uint8_t *head, uint8_t *tail, tick_t now,
                                 tick_t abs_deadline, uint32_t irq_key)
{
    if (!deadline_before(now, abs_deadline)) {
        arch_irq_unlock(irq_key);
        return -ETIMEDOUT;
    }

    task_t *self    = sched_current_task;
    self->wait_rc   = EOK;
    self->wait_head = head;
    self->wait_tail = tail;
    self->flags |= TASK_FLAG_TIMED;
    list_append(head, tail, self);
    deadline_insert(self, abs_deadline);
    self->state = TASK_BLOCKED;

    reschedule_with_now_locked(1u, now);
    int rc = self->wait_rc;
    arch_irq_unlock(irq_key);
    return rc;
}

int sched_wait_enqueue_until(uint8_t *head, uint8_t *tail, tick_t abs_deadline, uint32_t irq_key)
{
    return sched_wait_enqueue_until_now(head, tail, arch_counter_read(), abs_deadline, irq_key);
}

static task_t *wait_wake_one_locked(uint8_t *head, uint8_t *tail)
{
    if (*head == TASK_NONE) {
        return NULL;
    }

    task_t *task = sched_slots[*head];
    list_remove(head, tail, task);
    if (task->flags & TASK_FLAG_TIMED) {
        task->flags &= (uint8_t)~TASK_FLAG_TIMED;
        deadline_remove(task);
        task->wait_head = NULL;
        task->wait_tail = NULL;
        task->wait_rc   = EOK;
    }
    task->state = TASK_READY;
    sched_ready_enqueue(task);
    return task;
}

int sched_wait_wake_one_nosched(uint8_t *head, uint8_t *tail)
{
    task_t *task = wait_wake_one_locked(head, tail);
    return (task && sched_current_task && task->priority < sched_current_task->priority) ? 1 : 0;
}

int sched_wait_wake_one(uint8_t *head, uint8_t *tail)
{
    task_t *task = wait_wake_one_locked(head, tail);
    if (!task) {
        return 0;
    }
    if (sched_current_task && task->priority < sched_current_task->priority) {
        reschedule_with_now_locked(0u, (tick_t)0);
    } else {
        rearm_deadline_locked(0u, (tick_t)0);
    }
    return 1;
}

int sched_wait_wake_all(uint8_t *head, uint8_t *tail)
{
    int woken   = 0;
    int preempt = 0;
    while (*head != TASK_NONE) {
        task_t *task = wait_wake_one_locked(head, tail);
        if (sched_current_task && task->priority < sched_current_task->priority) {
            preempt = 1;
        }
        woken++;
    }
    if (preempt) {
        reschedule_with_now_locked(0u, (tick_t)0);
    } else if (woken > 0) {
        rearm_deadline_locked(0u, (tick_t)0);
    }
    return woken;
}

void waitq_wait(waitq_t *wq)
{
    uint32_t key = arch_irq_lock();
    sched_wait_enqueue(&wq->head, &wq->tail, key);
}

void waitq_wait_locked(waitq_t *wq, uint32_t irq_key)
{
    sched_wait_enqueue(&wq->head, &wq->tail, irq_key);
}

int waitq_wait_until_locked(waitq_t *wq, tick_t abs_deadline, uint32_t irq_key)
{
    return sched_wait_enqueue_until(&wq->head, &wq->tail, abs_deadline, irq_key);
}

int waitq_wake_one(waitq_t *wq)
{
    uint32_t key   = arch_irq_lock();
    int      woken = sched_wait_wake_one(&wq->head, &wq->tail);
    arch_irq_unlock(key);
    return woken;
}

int waitq_wake_all(waitq_t *wq)
{
    uint32_t key   = arch_irq_lock();
    int      woken = sched_wait_wake_all(&wq->head, &wq->tail);
    arch_irq_unlock(key);
    return woken;
}

void sched_set_priority(task_t *task, uint8_t priority)
{
    if (!task || task == &sched_idle_task || task->priority == priority || priority >= IDLE_PRIORITY) {
        return;
    }
    if (task->state == TASK_READY) {
        sched_ready_dequeue(task);
        task->priority = priority;
        sched_ready_enqueue(task);
    } else {
        task->priority = priority;
    }
}

void sched_timer_isr(void)
{
    uint32_t key = arch_irq_lock();
    armed_valid  = 0u;

    tick_t now = arch_counter_read();
    sched_deadline_sync_locked(now);

#if RR_SLICE_US > 0
    if (rr_active && !deadline_before(now, rr_deadline)) {
        rr_active = 0u;
        task_t *cur = sched_current_task;
        if (cur && cur != &sched_idle_task && cur->state == TASK_RUNNING &&
            sched_ready_mask != 0u &&
            arch_count_trailing_zeros32(sched_ready_mask) >= cur->priority &&
            sched_ready_head[cur->priority] != TASK_NONE) {
            sched_rotate_rr_locked();
            rearm_deadline_locked(1u, now);
            arch_irq_unlock(key);
            return;
        }
    }
#endif

    reschedule_with_now_locked(1u, now);
    arch_irq_unlock(key);
}

uint32_t *arch_prepare_next_task(uint32_t *current_sp)
{
    task_t *prev = sched_current_task;
    if (prev) {
        prev->stack_ptr = current_sp;
    }
    if (sched_pending_next_task) {
        sched_current_task      = sched_pending_next_task;
        sched_pending_next_task = NULL;
    }
#if HAS_MPU && TARGET_ARMV7EM
    if (sched_current_task) {
        arch_mpu_set_stack_guard(sched_current_task->stack_base);
    }
#endif
#if ENABLE_STACK_GUARD
    if (prev && !arch_stack_guard_check(prev->stack_base, current_sp)) {
        sched_overflow_notify(prev);
    }
#endif
    return sched_current_task ? sched_current_task->stack_ptr : current_sp;
}
