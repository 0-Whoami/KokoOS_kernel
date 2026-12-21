/**
 * @file kernel/src/sched.c
 * @brief Core priority-preemptive tickless deadline scheduler and task storage.
 */

#include "sched_priv.h"
#include <kernel/arch.h>
#include <kernel/critical.h>
#include <kernel/waitq.h>

_Static_assert(offsetof(task_t, stack_ptr) == 0,
               "stack_ptr must be the first member of task_t");
_Static_assert(offsetof(sched_ctx_t, current) == 0,
               "sched_ctx.current must be at offset 0 for context.S");
_Static_assert(offsetof(sched_ctx_t, pending) == sizeof(task_t *),
               "sched_ctx.pending must follow current for context.S");
_Static_assert(TASK_NONE == 0u, "TASK_NONE must be 0");
_Static_assert(TASK_UNUSED == 0u, "TASK_UNUSED must be 0");

/** @brief Whether task_t carries the intrusive circular queue `next` link. */
#define HAS_WAITQ_LINK (!UNIQUE_PRIORITIES || ENABLE_SYNC || ENABLE_EVENT)

#if TARGET_HOST
/** @brief Static TCB for the host idle fiber (index `0`) in `.bss.tcbs.0`. */
task_t sched_idle_task
    __attribute__((section(".bss.tcbs.0"), used, aligned(_Alignof(task_t))));
/** @brief Aligned stack buffer for the host idle fiber. */
static uint8_t idle_stack[IDLE_STACK_SIZE] __attribute__((aligned(TASK_STACK_ALIGN)));
/** @brief Number of live user tasks (excluding idle) for host scheduler shutdown. */
static uint16_t active_user_tasks;
#endif

/** @brief Ready bitmap: bit `p` in Profile G (`sched_ready_tail[p] != TASK_NONE`), or bit `rank` in Profile S. */
uint32_t sched_ready_mask;

#if !UNIQUE_PRIORITIES
/** @brief Per-priority circular FIFO ready-queue tail slot indices (`TASK_NONE` when empty). */
uint8_t sched_ready_tail[MAX_PRIORITIES - 1];
#endif

/** @brief Consolidated currently-running and deferred-switch task pointers. */
sched_ctx_t sched_ctx;

#if ENABLE_SYNC
/** @brief Cached current task slot ID (`0` when idle or before sched_start()). */
uint8_t sched_cur_id;
#endif

/**
 * @brief Updates cached @ref sched_cur_id to match @p cur when `ENABLE_SYNC == 1`.
 */
static inline void sched_sync_cur_id(const task_t *cur)
{
#if ENABLE_SYNC
    sched_cur_id = cur ? sched_tcb_id(cur) : 0u;
#else
    (void)cur;
#endif
}

#if ENABLE_HOOKS
/** @brief Registered optional idle enter/exit callbacks (invoked unlocked around sleep). */
static sched_idle_hook_t idle_enter_hook;
static sched_idle_hook_t idle_exit_hook;
#endif

#if ENABLE_TIMERS
/** @brief Head slot index of the ascending deadline queue (`TASK_NONE` when empty). */
static uint8_t sleep_head;
/** @brief Cached currently programmed hardware deadline state (avoids redundant MMIO). */
static tick_t  armed_deadline;
static uint8_t armed_valid;
#endif

#if ENABLE_RR && (RR_SLICE_US > 0)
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

#if HAS_WAITQ_LINK
/**
 * @brief Appends @p task to the tail of circular singly-linked queue @p tail.
 */
static void cq_push_back(uint8_t *tail, task_t *task)
{
    KERNEL_ASSERT(task != NULL);
    KERNEL_ASSERT(task->next == TASK_NONE);
    uint8_t id       = sched_tcb_id(task);
    uint8_t old_tail = *tail;
    if (old_tail == TASK_NONE) {
        task->next = id;
    } else {
        task_t *tp = sched_tcb(old_tail);
        task->next = tp->next;
        tp->next   = id;
    }
    *tail = id;
}

#if !TARGET_HOST && !UNIQUE_PRIORITIES
/**
 * @brief Prepends @p task to the head of circular singly-linked queue @p tail.
 */
static void cq_push_front(uint8_t *tail, task_t *task)
{
    KERNEL_ASSERT(task != NULL);
    KERNEL_ASSERT(task->next == TASK_NONE);
    uint8_t id       = sched_tcb_id(task);
    uint8_t old_tail = *tail;
    if (old_tail == TASK_NONE) {
        task->next = id;
        *tail      = id;
    } else {
        task_t *tp = sched_tcb(old_tail);
        task->next = tp->next;
        tp->next   = id;
    }
}
#endif

/**
 * @brief Pops and returns the head task from circular singly-linked queue @p tail.
 */
static task_t *cq_pop_front(uint8_t *tail)
{
    uint8_t old_tail = *tail;
    if (old_tail == TASK_NONE) {
        return NULL;
    }
    task_t *tp      = sched_tcb(old_tail);
    uint8_t head_id = tp->next;
    task_t *head    = sched_tcb(head_id);
    if (head_id == old_tail) {
        *tail = TASK_NONE;
    } else {
        tp->next = head->next;
    }
    head->next = TASK_NONE;
    return head;
}

#if !UNIQUE_PRIORITIES || (ENABLE_TIMERS && (ENABLE_SYNC || ENABLE_EVENT))
/**
 * @brief Removes @p target from circular singly-linked queue @p tail.
 */
static void cq_remove(uint8_t *tail, task_t *target)
{
    uint8_t old_tail = *tail;
    if (old_tail == TASK_NONE) {
        return;
    }
    uint8_t target_id = sched_tcb_id(target);
    uint8_t prev_id   = old_tail;
    task_t *prev      = sched_tcb(prev_id);
    for (;;) {
        uint8_t cur_id = prev->next;
        if (cur_id == target_id) {
            if (cur_id == prev_id) {
                *tail = TASK_NONE;
            } else {
                prev->next = target->next;
                if (target_id == old_tail) {
                    *tail = prev_id;
                }
            }
            target->next = TASK_NONE;
            return;
        }
        if (cur_id == old_tail) {
            return;
        }
        prev_id = cur_id;
        prev    = sched_tcb(prev_id);
    }
}
#endif
#endif /* HAS_WAITQ_LINK */

void sched_ready_enqueue(task_t *task)
{
#if UNIQUE_PRIORITIES
    uint32_t rank = sched_task_rank(task);
    KERNEL_ASSERT(rank < 32u);
    sched_ready_mask |= (1u << rank);
#else
    KERNEL_ASSERT(task->priority < IDLE_PRIORITY);
    uint8_t prio = task->priority;
    cq_push_back(&sched_ready_tail[prio], task);
    sched_ready_mask |= (1u << prio);
#endif
}

#if !TARGET_HOST
/**
 * @brief Enqueues @p task at the head of its ready queue when displaced before PendSV runs.
 */
static void sched_ready_enqueue_front(task_t *task)
{
#if UNIQUE_PRIORITIES
    sched_ready_enqueue(task);
#else
    KERNEL_ASSERT(task->priority < IDLE_PRIORITY);
    uint8_t prio = task->priority;
    cq_push_front(&sched_ready_tail[prio], task);
    sched_ready_mask |= (1u << prio);
#endif
}
#endif

void sched_ready_dequeue(task_t *task)
{
#if UNIQUE_PRIORITIES
    uint32_t rank = sched_task_rank(task);
    KERNEL_ASSERT(rank < 32u);
    sched_ready_mask &= ~(1u << rank);
#else
    uint8_t prio = task->priority;
    cq_remove(&sched_ready_tail[prio], task);
    if (sched_ready_tail[prio] == TASK_NONE) {
        sched_ready_mask &= ~(1u << prio);
    }
#endif
}

/**
 * @brief Pops and returns the highest-priority runnable task (`sched_ready_mask != 0`).
 */
static task_t *sched_ready_pop_highest(void)
{
    uint32_t bit = sched_ctz32(sched_ready_mask);
#if UNIQUE_PRIORITIES
    sched_ready_mask &= ~(1u << bit);
    return sched_task_by_rank(bit);
#else
    task_t *next = cq_pop_front(&sched_ready_tail[bit]);
    if (sched_ready_tail[bit] == TASK_NONE) {
        sched_ready_mask &= ~(1u << bit);
    }
    return next;
#endif
}

#if ENABLE_TIMERS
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
    uint8_t id       = sched_tcb_id(task);
    task->deadline   = abs_tick;
    task->timer_prev = TASK_NONE;
    task->timer_next = TASK_NONE;

    if (sleep_head == TASK_NONE ||
        deadline_before(abs_tick, sched_tcb(sleep_head)->deadline)) {
        task->timer_next = sleep_head;
        if (sleep_head != TASK_NONE) {
            sched_tcb(sleep_head)->timer_prev = id;
        }
        sleep_head = id;
        return;
    }

    task_t *cur = sched_tcb(sleep_head);
    while (cur->timer_next != TASK_NONE &&
           !deadline_before(abs_tick, sched_tcb(cur->timer_next)->deadline)) {
        cur = sched_tcb(cur->timer_next);
    }
    task->timer_next = cur->timer_next;
    task->timer_prev = sched_tcb_id(cur);
    if (cur->timer_next != TASK_NONE) {
        sched_tcb(cur->timer_next)->timer_prev = id;
    }
    cur->timer_next = id;
}

/**
 * @brief Removes @p task from the deadline queue.
 */
static void deadline_remove(task_t *task)
{
    uint8_t id = sched_tcb_id(task);
    if (task->timer_prev != TASK_NONE) {
        sched_tcb(task->timer_prev)->timer_next = task->timer_next;
    } else if (sleep_head == id) {
        sleep_head = task->timer_next;
    }
    if (task->timer_next != TASK_NONE) {
        sched_tcb(task->timer_next)->timer_prev = task->timer_prev;
    }
    task->timer_next = TASK_NONE;
    task->timer_prev = TASK_NONE;
}

static void rearm_deadline_locked(uint8_t have_now, tick_t now)
{
    int    has_sleep = (sleep_head != TASK_NONE);
    tick_t earliest  = has_sleep ? sched_tcb(sleep_head)->deadline : (tick_t)0;

#if ENABLE_RR && (RR_SLICE_US > 0)
    task_t *cur = sched_ctx.current;
    if (cur &&
#if TARGET_HOST
        cur != &sched_idle_task &&
#endif
        cur->state == TASK_RUNNING &&
        sched_ready_tail[cur->priority] != TASK_NONE) {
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
           !deadline_before(now, sched_tcb(sleep_head)->deadline)) {
        task_t *task = sched_tcb(sleep_head);
        sleep_head   = task->timer_next;
        if (sleep_head != TASK_NONE) {
            sched_tcb(sleep_head)->timer_prev = TASK_NONE;
        }
        task->timer_next = TASK_NONE;
        task->timer_prev = TASK_NONE;

        if (task->flags & TASK_FLAG_TIMED) {
            task->flags = (uint8_t)((task->flags & ~TASK_FLAG_TIMED) | TASK_FLAG_TIMEDOUT);
#if ENABLE_SYNC || ENABLE_EVENT
            if (task->waitq) {
                cq_remove(&task->waitq->tail, task);
                task->waitq = NULL;
            }
#endif
        }
        task->state = TASK_READY;
        sched_ready_enqueue(task);
    }
}
#endif /* ENABLE_TIMERS */

static void switch_to_locked(task_t *prev, task_t *next)
{
#if !TARGET_HOST
    if (next == SCHED_IDLE_TOKEN) {
#if ENABLE_RR && (RR_SLICE_US > 0)
        rr_active = 0u;
#endif
        sched_ctx.pending = SCHED_IDLE_TOKEN;
        arch_yield();
        return;
    }
#endif
    next->state = TASK_RUNNING;
    if (next == prev) {
#if !TARGET_HOST
        sched_ctx.pending = NULL;
#endif
        return;
    }

#if ENABLE_RR && (RR_SLICE_US > 0)
    rr_active = 0u;
#endif

#if TARGET_HOST
    sched_ctx.current = next;
    sched_sync_cur_id(next);
    arch_switch_context(&prev->stack_ptr, next->stack_ptr);
#else
    sched_ctx.pending = next;
    arch_yield();
#endif
}

#if ENABLE_RR && (RR_SLICE_US > 0)
void sched_rotate_rr_locked(void)
{
#if !TARGET_HOST
    if (sched_ctx.pending) {
        return;
    }
#endif
    task_t *prev = sched_ctx.current;
    if (!prev ||
#if TARGET_HOST
        prev == &sched_idle_task ||
#endif
        prev->state != TASK_RUNNING) {
        return;
    }
    uint8_t prio = prev->priority;
    if (sched_ready_tail[prio] == TASK_NONE) {
        return;
    }
    prev->state = TASK_READY;
    sched_ready_enqueue(prev);
    task_t *next = cq_pop_front(&sched_ready_tail[prio]);
    if (sched_ready_tail[prio] == TASK_NONE) {
        sched_ready_mask &= ~(1u << prio);
    }
    switch_to_locked(prev, next);
}
#endif

static void reschedule_with_now_locked(uint8_t have_now, tick_t now)
{
#if ENABLE_TIMERS
    if (sleep_head != TASK_NONE) {
        if (!have_now) {
            now      = arch_counter_read();
            have_now = 1u;
        }
        sched_deadline_sync_locked(now);
    }
#else
    (void)have_now;
    (void)now;
#endif

    task_t *prev = sched_ctx.current;
#if !TARGET_HOST
    if (!prev) {
        if (sched_ready_mask == 0u) {
#if ENABLE_TIMERS
            rearm_deadline_locked(have_now, now);
#endif
            return;
        }
        task_t *pend = sched_ctx.pending;
        if (pend && pend != SCHED_IDLE_TOKEN && pend->state == TASK_RUNNING) {
            uint32_t top = sched_ctz32(sched_ready_mask);
#if UNIQUE_PRIORITIES
            if (top >= sched_task_rank(pend)) {
#else
            if (top >= pend->priority) {
#endif
#if ENABLE_TIMERS
                rearm_deadline_locked(have_now, now);
#endif
                return;
            }
            pend->state = TASK_READY;
            sched_ready_enqueue_front(pend);
        }
        task_t *next      = sched_ready_pop_highest();
        next->state       = TASK_RUNNING;
        sched_ctx.pending = next;
        arch_yield();
#if ENABLE_TIMERS
        rearm_deadline_locked(have_now, now);
#endif
        return;
    }
#else
    if (!prev) {
        return;
    }
#endif

#if TARGET_HOST
    task_t *running = prev;
#else
    /* Compare and requeue against the pending task when PendSV has not switched yet. */
    task_t *running = (sched_ctx.pending && sched_ctx.pending != SCHED_IDLE_TOKEN)
                          ? sched_ctx.pending
                          : prev;
#endif

#if ENABLE_STACK_GUARD && TARGET_HOST
    if (!arch_stack_guard_check(prev->stack_base, prev->stack_ptr)) {
        sched_overflow_notify(prev);
    }
#endif

    if (sched_ready_mask == 0u) {
        if (running->state != TASK_RUNNING) {
#if TARGET_HOST
            switch_to_locked(prev, &sched_idle_task);
#else
            switch_to_locked(prev, SCHED_IDLE_TOKEN);
#endif
        }
#if ENABLE_TIMERS
        rearm_deadline_locked(have_now, now);
#endif
        return;
    }

    uint32_t top = sched_ctz32(sched_ready_mask);
    if (running->state == TASK_RUNNING) {
        int preempt;
#if UNIQUE_PRIORITIES
#if TARGET_HOST
        preempt = (running == &sched_idle_task) || (top < sched_task_rank(running));
#else
        preempt = (top < sched_task_rank(running));
#endif
#elif ENABLE_RR && (RR_SLICE_US > 0)
#if !TARGET_HOST
        preempt = (running != prev) ? (top < running->priority)
                                    : (top <= running->priority);
#else
        preempt = (top <= running->priority);
#endif
#else
        preempt = (top < running->priority);
#endif
        if (!preempt) {
#if ENABLE_TIMERS
            rearm_deadline_locked(have_now, now);
#endif
            return;
        }
        running->state = TASK_READY;
#if TARGET_HOST
        if (running != &sched_idle_task)
#endif
        {
#if !TARGET_HOST
            if (running != prev) {
                sched_ready_enqueue_front(running);
            } else
#endif
            {
                sched_ready_enqueue(running);
            }
        }
    }

    task_t *next = sched_ready_pop_highest();
    switch_to_locked(prev, next);
#if ENABLE_TIMERS
    rearm_deadline_locked(have_now, now);
#endif
}

void sched_reschedule_locked(void)
{
    reschedule_with_now_locked(0u, (tick_t)0);
}

uint32_t sched_block_unlock(uint32_t key)
{
    sched_reschedule_locked();
    arch_irq_unlock(key);
    return arch_irq_lock();
}

#if !TARGET_HOST
int sched_has_ready_or_pending_irq(void)
{
    if (sched_ready_mask != 0u || sched_ctx.pending != NULL) {
        return 1;
    }
#if ENABLE_TIMERS
    return arch_deadline_pending();
#else
    return 0;
#endif
}

#if ENABLE_TIMERS
void sched_idle_sync_locked(void)
{
    uint8_t have_now = 0u;
    tick_t  now      = (tick_t)0;
    if (sleep_head != TASK_NONE) {
        now      = arch_counter_read();
        have_now = 1u;
        sched_deadline_sync_locked(now);
    }
    if (sched_ready_mask != 0u) {
        reschedule_with_now_locked(have_now, now);
        return;
    }
    rearm_deadline_locked(have_now, now);
}
#endif

#if ENABLE_HOOKS
void sched_idle_enter_hook(void)
{
    if (idle_enter_hook) {
        idle_enter_hook();
    }
}

void sched_idle_exit_hook(void)
{
    if (idle_exit_hook) {
        idle_exit_hook();
    }
}
#endif
#endif /* !TARGET_HOST */

#if TARGET_HOST
static void *idle_entry(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t key = arch_irq_lock();
#if ENABLE_TIMERS
        if (sleep_head != TASK_NONE) {
            sched_deadline_sync_locked(arch_counter_read());
        }
        if (active_user_tasks == 0u && sleep_head == TASK_NONE)
#else
        if (active_user_tasks == 0u)
#endif
        {
            sched_ctx.current     = NULL;
            sched_ctx.pending     = NULL;
            sched_sync_cur_id(NULL);
            sched_idle_task.state = TASK_READY;
            arch_irq_unlock(key);
            arch_stop_scheduler();
        }

        if (sched_ready_mask != 0u) {
            reschedule_with_now_locked(0u, (tick_t)0);
            arch_irq_unlock(key);
            continue;
        }

#if ENABLE_HOOKS
        if (idle_enter_hook) {
            arch_irq_unlock(key);
            idle_enter_hook();
            key = arch_irq_lock();
#if ENABLE_TIMERS
            if (sleep_head != TASK_NONE) {
                sched_deadline_sync_locked(arch_counter_read());
            }
#endif
            if (sched_ready_mask != 0u) {
                reschedule_with_now_locked(0u, (tick_t)0);
                arch_irq_unlock(key);
                if (idle_exit_hook) {
                    idle_exit_hook();
                }
                continue;
            }
        }
#endif

#if ENABLE_TIMERS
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
#if ENABLE_HOOKS
            if (idle_enter_hook && idle_exit_hook) {
                idle_exit_hook();
            }
#endif
            continue;
        }
#endif

        arch_idle_wait();
#if ENABLE_TIMERS
        armed_valid = 0u;
#endif
#if ENABLE_HOOKS
        if (idle_exit_hook) {
            arch_irq_unlock(key);
            idle_exit_hook();
            key = arch_irq_lock();
        }
#endif
#if ENABLE_TIMERS
        sched_deadline_sync_locked(arch_counter_read());
#endif
        if (sched_ready_mask != 0u) {
            sched_reschedule_locked();
        }
        arch_irq_unlock(key);
    }
    return NULL;
}
#endif /* TARGET_HOST */

void sched_free_slot_only(task_t *t)
{
    t->state = TASK_UNUSED;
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

static void task_setup(task_t *tcb,
                       void *stack_addr, size_t stack_bytes,
                       uint8_t priority, uint8_t flags,
                       void *(*entry)(void *), void *arg)
{
#if ENABLE_TIMERS
    tcb->deadline = (tick_t)0;
    tcb->timer_next = TASK_NONE;
    tcb->timer_prev = TASK_NONE;
#if ENABLE_SYNC || ENABLE_EVENT
    tcb->waitq = NULL;
#endif
#endif
#if ENABLE_TASK_JOIN
    tcb->exit_value = NULL;
    tcb->joiner     = TASK_NONE;
#endif
#if ENABLE_TASK_ERRNO
    tcb->task_errno = 0;
#endif
#if ENABLE_SYNC && ENABLE_PI
    tcb->held_mutexes = NULL;
#endif
#if !UNIQUE_PRIORITIES
    tcb->priority = priority;
#else
    (void)priority;
#endif
#if ENABLE_PI
    tcb->base_priority = priority;
#endif
    tcb->flags = flags;
#if HAS_WAITQ_LINK
    tcb->next = TASK_NONE;
#endif
#if ENABLE_STACK_GUARD || HAS_MPU
    tcb->stack_base = stack_addr;
#endif
    tcb->stack_ptr = arch_stack_init(stack_addr, stack_bytes,
                                     entry, arg,
#if ENABLE_TASK_EXIT
                                     (void (*)(void *))task_exit
#else
                                     NULL
#endif
                                     );
#if ENABLE_STACK_GUARD
    arch_stack_guard_init(stack_addr, stack_bytes);
#endif
    tcb->state = TASK_READY;
}

void sched_task_init_and_schedule(task_t *tcb,
                                  void *stack_addr, size_t stack_bytes,
                                  uint8_t priority, uint8_t flags,
                                  void *(*entry)(void *), void *arg,
                                  task_id_t *out_id)
{
    task_setup(tcb, stack_addr, stack_bytes, priority, flags, entry, arg);
#if TARGET_HOST
    active_user_tasks++;
#endif
    sched_ready_enqueue(tcb);

    if (out_id) {
        *out_id = sched_tcb_id(tcb);
    }

    if (sched_ctx.current && sched_task_higher_prio(tcb, sched_ctx.current)) {
        reschedule_with_now_locked(0u, (tick_t)0);
    }
#if ENABLE_TIMERS
    else if (sched_ctx.current) {
        rearm_deadline_locked(0u, (tick_t)0);
    }
#endif
}

#if ENABLE_HOOKS
void sched_set_idle_hooks(sched_idle_hook_t on_enter, sched_idle_hook_t on_exit)
{
    uint32_t key    = arch_irq_lock();
    idle_enter_hook = on_enter;
    idle_exit_hook  = on_exit;
    arch_irq_unlock(key);
}
#endif

#if TARGET_HOST
/** @brief Resets all scheduler globals and TCB states between host unit test suites. */
static void sched_reset(void)
{
    sched_ready_mask  = 0u;
    sched_ctx.current = NULL;
    sched_ctx.pending = NULL;
    sched_sync_cur_id(NULL);
    active_user_tasks = 0u;
#if ENABLE_TIMERS
    sleep_head     = TASK_NONE;
    armed_deadline = (tick_t)0;
    armed_valid    = 0u;
#endif
#if ENABLE_HOOKS
    idle_enter_hook = NULL;
    idle_exit_hook  = NULL;
#endif
#if ENABLE_RR && (RR_SLICE_US > 0)
    rr_deadline = (tick_t)0;
    rr_active   = 0u;
#endif
#if ENABLE_TASK_ERRNO
    sched_boot_errno = 0;
#endif
#if !UNIQUE_PRIORITIES
    for (uint16_t i = 0; i < MAX_PRIORITIES - 1; i++) {
        sched_ready_tail[i] = TASK_NONE;
    }
#endif
    for (task_t *t = __start_tcbs; t < __stop_tcbs; t++) {
        t->state = TASK_UNUSED;
    }
#if ENABLE_DYN_TASK
    sched_dyn_reset();
#endif
}
#endif

void sched_init(void)
{
#if TARGET_HOST
    sched_reset();
#endif
    arch_init();
#if TARGET_HOST
    task_setup(&sched_idle_task, idle_stack, IDLE_STACK_SIZE, IDLE_PRIORITY,
               TASK_FLAG_DETACHED | TASK_FLAG_STATIC, idle_entry, NULL);
#endif
}

void sched_start(void)
{
    uint32_t key = arch_irq_lock();
#if TARGET_HOST
    /* Re-initialize idle fiber so multiple sched_start() runs never resume stale frames. */
    task_setup(&sched_idle_task, idle_stack, IDLE_STACK_SIZE, IDLE_PRIORITY,
               TASK_FLAG_DETACHED | TASK_FLAG_STATIC, idle_entry, NULL);
    task_t *first = &sched_idle_task;
#else
    task_t *first = NULL;
#endif
    if (sched_ready_mask != 0u) {
        first = sched_ready_pop_highest();
    }
#if TARGET_HOST
    first->state      = TASK_RUNNING;
    sched_ctx.current = first;
    sched_sync_cur_id(first);
#else
    if (first) {
        first->state      = TASK_RUNNING;
        sched_ctx.current = first;
        sched_sync_cur_id(first);
#if HAS_MPU
        arch_mpu_set_stack_guard(first->stack_base);
#endif
    } else {
        sched_ctx.current = NULL;
        sched_sync_cur_id(NULL);
    }
    sched_ctx.pending = NULL;
#endif
#if ENABLE_TIMERS
    rearm_deadline_locked(0u, (tick_t)0);
#endif
    arch_irq_unlock(key);

    arch_start_first_task(first ? first->stack_ptr : NULL);
}

int task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes,
                       uint8_t priority, uint8_t detached,
                       void *(*entry)(void *), void *arg, task_id_t *out_id)
{
#if ENABLE_RUNTIME_CHECKS
    if (!tcb || !stack_addr || stack_bytes < 512u || !entry ||
#if !UNIQUE_PRIORITIES
        priority >= IDLE_PRIORITY ||
#endif
        (((uintptr_t)stack_addr & (TASK_STACK_ALIGN - 1u)) != 0u)) {
        return -EINVAL;
    }
#endif

#if TARGET_HOST
    KERNEL_ASSERT((uintptr_t)tcb > (uintptr_t)__start_tcbs &&
                  (uintptr_t)tcb < (uintptr_t)__stop_tcbs);
#if ENABLE_RUNTIME_CHECKS
    if ((uintptr_t)tcb <= (uintptr_t)__start_tcbs ||
        (uintptr_t)tcb >= (uintptr_t)__stop_tcbs) {
        return -EINVAL;
    }
#endif
#else
    KERNEL_ASSERT((uintptr_t)tcb >= (uintptr_t)__start_tcbs &&
                  (uintptr_t)tcb < (uintptr_t)__stop_tcbs);
#if ENABLE_RUNTIME_CHECKS
    if ((uintptr_t)tcb < (uintptr_t)__start_tcbs ||
        (uintptr_t)tcb >= (uintptr_t)__stop_tcbs) {
        return -EINVAL;
    }
#endif
#endif

    uint32_t key = arch_irq_lock();
    if (tcb->state != TASK_UNUSED) {
        arch_irq_unlock(key);
        return -EBUSY;
    }

    uint8_t flags = (uint8_t)(TASK_FLAG_STATIC | (detached ? TASK_FLAG_DETACHED : 0u));
    sched_task_init_and_schedule(tcb, stack_addr, stack_bytes, priority,
                                 flags, entry, arg, out_id);
    arch_irq_unlock(key);
    return EOK;
}

#if ENABLE_TASK_EXIT
_Noreturn void task_exit(void *exit_value)
{
    uint32_t key  = arch_irq_lock();
    task_t  *self = sched_ctx.current;
#if TARGET_HOST
    active_user_tasks--;
#endif

#if ENABLE_TASK_JOIN
    sched_join_on_exit(self, exit_value);
#else
    (void)exit_value;
    sched_free_slot_and_tcb(self);
#endif

    sched_reschedule_locked();
    arch_irq_unlock(key);
    for (;;) {
#if TARGET_HOST
        key = arch_irq_lock();
        arch_idle_wait();
        arch_irq_unlock(key);
#else
        __asm__ volatile("wfi");
#endif
    }
}
#endif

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
    return sched_ctx.current ? sched_tcb_id(sched_ctx.current) : 0u;
}

void task_yield(void)
{
    uint32_t key = arch_irq_lock();
#if !UNIQUE_PRIORITIES
    task_t *cur = sched_ctx.current;
    if (cur &&
#if TARGET_HOST
        cur != &sched_idle_task &&
#endif
        cur->state == TASK_RUNNING &&
        sched_ready_tail[cur->priority] != TASK_NONE &&
        (sched_ready_mask == 0u || sched_ctz32(sched_ready_mask) >= cur->priority)) {
#if !TARGET_HOST
        if (!sched_ctx.pending)
#endif
        {
            uint8_t prio = cur->priority;
            cur->state   = TASK_READY;
            sched_ready_enqueue(cur);
            task_t *next = cq_pop_front(&sched_ready_tail[prio]);
            if (sched_ready_tail[prio] == TASK_NONE) {
                sched_ready_mask &= ~(1u << prio);
            }
            switch_to_locked(cur, next);
#if ENABLE_TIMERS && ENABLE_RR && (RR_SLICE_US > 0)
            rearm_deadline_locked(0u, (tick_t)0);
#endif
            arch_irq_unlock(key);
            return;
        }
    }
#endif
    sched_reschedule_locked();
    arch_irq_unlock(key);
}

#if ENABLE_TIMERS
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
#if ENABLE_RUNTIME_CHECKS
    if (!out_ticks) {
        return -EINVAL;
    }
#endif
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
    task_t *self = sched_ctx.current;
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

int (task_sleep_us)(uint64_t us)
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
#endif /* ENABLE_TIMERS */

task_t *sched_task(uint8_t id)
{
#if TARGET_HOST
    return ((size_t)id < sched_tcb_count()) ? sched_tcb(id) : NULL;
#else
    return (id != TASK_NONE && (size_t)id <= sched_tcb_count()) ? sched_tcb(id) : NULL;
#endif
}

void wait1_wait_locked(wait1_t *w, uint32_t irq_key)
{
    task_t *self = sched_ctx.current;
#if ENABLE_TIMERS
    self->flags &= (uint8_t)~(TASK_FLAG_TIMED | TASK_FLAG_TIMEDOUT);
#if ENABLE_SYNC || ENABLE_EVENT
    self->waitq = NULL;
#endif
#endif
    KERNEL_ASSERT(w->waiter == TASK_NONE);
    w->waiter   = sched_tcb_id(self);
    self->state = TASK_BLOCKED;
    sched_reschedule_locked();
    arch_irq_unlock(irq_key);
}

#if UNIQUE_PRIORITIES && !TARGET_HOST
/**
 * @brief Hands off directly via `sched_ctx.pending` when @p woken preempts
 *        the active/pending task, avoiding ready-bitmap enqueue/`ctz`/dequeue.
 *
 * Falls back (`0`) when timers have pending deadlines or @p woken does not beat
 * the current/pending task.
 *
 * @param[in,out] woken Newly unblocked task (not yet enqueued in `sched_ready_mask`).
 * @return `1` if direct handoff occurred, `0` otherwise.
 * @pre Caller holds `arch_irq_lock()`.
 */
static inline int sched_direct_handoff_locked(task_t *woken)
{
#if ENABLE_TIMERS
    if (sleep_head != TASK_NONE) {
        return 0;
    }
#endif
    task_t *prev = sched_ctx.current;
    task_t *pend = sched_ctx.pending;
    if (prev && !sched_task_higher_prio(woken, prev)) {
        return 0;
    }
    if (pend && pend != SCHED_IDLE_TOKEN &&
        sched_task_rank(woken) >= sched_task_rank(pend)) {
        return 0;
    }
    if (pend && pend != SCHED_IDLE_TOKEN) {
        pend->state = TASK_READY;
        sched_ready_enqueue_front(pend);
    } else if (prev && prev->state == TASK_RUNNING) {
        prev->state = TASK_READY;
        sched_ready_enqueue(prev);
    }
    woken->state      = TASK_RUNNING;
    sched_ctx.pending = woken;
    arch_yield();
    return 1;
}
#endif

int wait1_wake_one(wait1_t *w)
{
    uint32_t key = arch_irq_lock();
    uint8_t  id  = w->waiter;
    if (id == TASK_NONE) {
        arch_irq_unlock(key);
        return 0;
    }
    w->waiter    = TASK_NONE;
    task_t *task = sched_tcb(id);
#if UNIQUE_PRIORITIES && !TARGET_HOST
    if (sched_direct_handoff_locked(task)) {
        arch_irq_unlock(key);
        return 1;
    }
#endif
    task->state  = TASK_READY;
    sched_ready_enqueue(task);
    if (!sched_ctx.current || sched_task_higher_prio(task, sched_ctx.current)) {
        reschedule_with_now_locked(0u, (tick_t)0);
    }
#if ENABLE_TIMERS
    else {
        rearm_deadline_locked(0u, (tick_t)0);
    }
#endif
    arch_irq_unlock(key);
    return 1;
}

#if HAS_WAITQ_LINK
void sched_wait_enqueue(waitq_t *wq, uint32_t irq_key)
{
    task_t *self = sched_ctx.current;
#if ENABLE_TIMERS
    self->flags &= (uint8_t)~(TASK_FLAG_TIMED | TASK_FLAG_TIMEDOUT);
#if ENABLE_SYNC || ENABLE_EVENT
    self->waitq = NULL;
#endif
#endif
    cq_push_back(&wq->tail, self);
    self->state = TASK_BLOCKED;
    sched_reschedule_locked();
    arch_irq_unlock(irq_key);
}

#if ENABLE_TIMERS && (ENABLE_SYNC || ENABLE_EVENT)
int sched_wait_enqueue_until_now(waitq_t *wq, tick_t now,
                                 tick_t abs_deadline, uint32_t irq_key)
{
    if (!deadline_before(now, abs_deadline)) {
        arch_irq_unlock(irq_key);
        return -ETIMEDOUT;
    }

    task_t *self = sched_ctx.current;
    self->waitq  = wq;
    self->flags  = (uint8_t)((self->flags & ~TASK_FLAG_TIMEDOUT) | TASK_FLAG_TIMED);
    cq_push_back(&wq->tail, self);
    deadline_insert(self, abs_deadline);
    self->state = TASK_BLOCKED;

    /* Unlock with ISB so deferred PendSV switches out before reading timeout state. */
    reschedule_with_now_locked(1u, now);
    arch_irq_unlock(irq_key);
    irq_key = arch_irq_lock();
    int rc  = (self->flags & TASK_FLAG_TIMEDOUT) ? -ETIMEDOUT : EOK;
    self->flags &= (uint8_t)~TASK_FLAG_TIMEDOUT;
    arch_irq_unlock(irq_key);
    return rc;
}

int sched_wait_enqueue_until(waitq_t *wq, tick_t abs_deadline, uint32_t irq_key)
{
    return sched_wait_enqueue_until_now(wq, arch_counter_read(), abs_deadline, irq_key);
}
#endif

/**
 * @brief Pops one waiter from @p wq and removes any associated deadline entry.
 */
static task_t *wait_pop_one_locked(waitq_t *wq)
{
    task_t *task = cq_pop_front(&wq->tail);
    if (!task) {
        return NULL;
    }
#if ENABLE_TIMERS
    if (task->flags & TASK_FLAG_TIMED) {
        task->flags &= (uint8_t)~(TASK_FLAG_TIMED | TASK_FLAG_TIMEDOUT);
        deadline_remove(task);
#if ENABLE_SYNC || ENABLE_EVENT
        task->waitq = NULL;
#endif
    }
#endif
    return task;
}

static task_t *wait_wake_one_locked(waitq_t *wq)
{
    task_t *task = wait_pop_one_locked(wq);
    if (!task) {
        return NULL;
    }
    task->state = TASK_READY;
    sched_ready_enqueue(task);
    return task;
}

int sched_wait_wake_one_nosched(waitq_t *wq)
{
    task_t *task = wait_wake_one_locked(wq);
    return (task && (!sched_ctx.current || sched_task_higher_prio(task, sched_ctx.current))) ? 1 : 0;
}

int sched_wait_wake_one(waitq_t *wq)
{
    task_t *task = wait_pop_one_locked(wq);
    if (!task) {
        return 0;
    }
#if UNIQUE_PRIORITIES && !TARGET_HOST
    if (sched_direct_handoff_locked(task)) {
        return 1;
    }
#endif
    task->state = TASK_READY;
    sched_ready_enqueue(task);
    if (!sched_ctx.current || sched_task_higher_prio(task, sched_ctx.current)) {
        reschedule_with_now_locked(0u, (tick_t)0);
    }
#if ENABLE_TIMERS
    else {
        rearm_deadline_locked(0u, (tick_t)0);
    }
#endif
    return 1;
}

int sched_wait_wake_all(waitq_t *wq)
{
    int woken   = 0;
    int preempt = 0;
    while (wq->tail != TASK_NONE) {
        task_t *task = wait_wake_one_locked(wq);
        if (!sched_ctx.current || sched_task_higher_prio(task, sched_ctx.current)) {
            preempt = 1;
        }
        woken++;
    }
    if (preempt) {
        reschedule_with_now_locked(0u, (tick_t)0);
    }
#if ENABLE_TIMERS
    else if (woken > 0) {
        rearm_deadline_locked(0u, (tick_t)0);
    }
#endif
    return woken;
}

void waitq_wait(waitq_t *wq)
{
    uint32_t key = arch_irq_lock();
    sched_wait_enqueue(wq, key);
}

void waitq_wait_locked(waitq_t *wq, uint32_t irq_key)
{
    sched_wait_enqueue(wq, irq_key);
}

#if ENABLE_TIMERS && (ENABLE_SYNC || ENABLE_EVENT)
int waitq_wait_until_locked(waitq_t *wq, tick_t abs_deadline, uint32_t irq_key)
{
    return sched_wait_enqueue_until(wq, abs_deadline, irq_key);
}
#endif

int waitq_wake_one(waitq_t *wq)
{
    uint32_t key   = arch_irq_lock();
    int      woken = sched_wait_wake_one(wq);
    arch_irq_unlock(key);
    return woken;
}

int waitq_wake_all(waitq_t *wq)
{
    uint32_t key   = arch_irq_lock();
    int      woken = sched_wait_wake_all(wq);
    arch_irq_unlock(key);
    return woken;
}
#endif /* HAS_WAITQ_LINK */

#if !UNIQUE_PRIORITIES
void sched_set_priority(task_t *task, uint8_t priority)
{
#if ENABLE_RUNTIME_CHECKS
    if (!task || priority >= IDLE_PRIORITY) {
        return;
    }
#endif
    if (
#if TARGET_HOST
        task == &sched_idle_task ||
#endif
        task->priority == priority) {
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
#endif

#if ENABLE_TIMERS
void sched_timer_isr(void)
{
    uint32_t key = arch_irq_lock();
    armed_valid  = 0u;

    tick_t now = arch_counter_read();
    sched_deadline_sync_locked(now);

#if ENABLE_RR && (RR_SLICE_US > 0)
    if (rr_active && !deadline_before(now, rr_deadline)) {
        rr_active   = 0u;
        task_t *cur = sched_ctx.current;
        if (cur &&
#if TARGET_HOST
            cur != &sched_idle_task &&
#endif
            cur->state == TASK_RUNNING &&
            sched_ready_mask != 0u &&
            sched_ctz32(sched_ready_mask) >= cur->priority &&
            sched_ready_tail[cur->priority] != TASK_NONE) {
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
#endif /* ENABLE_TIMERS */

#if !TARGET_HOST && ENABLE_SYNC && !(HAS_MPU || ENABLE_STACK_GUARD)
/** @brief Updates cached @ref sched_cur_id from incoming TCB pointer (called by PendSV_Handler). */
void sched_set_cur_id_from_tcb(const task_t *t)
{
    sched_cur_id = t ? sched_tcb_id(t) : 0u;
}
#endif

uint32_t *sched_prepare_next_task(uint32_t *current_sp)
{
    task_t *prev = sched_ctx.current;
    if (prev) {
        prev->stack_ptr = current_sp;
    }
    task_t *pend = sched_ctx.pending;
#if !TARGET_HOST
    if (pend == SCHED_IDLE_TOKEN) {
        sched_ctx.current = NULL;
        sched_ctx.pending = NULL;
        sched_sync_cur_id(NULL);
#if ENABLE_STACK_GUARD
        if (prev && !arch_stack_guard_check(prev->stack_base, current_sp)) {
            sched_overflow_notify(prev);
        }
#endif
        return (uint32_t *)SCHED_IDLE_TOKEN;
    }
#endif
    if (pend) {
        sched_ctx.current = pend;
        sched_ctx.pending = NULL;
        sched_sync_cur_id(pend);
    }
#if HAS_MPU && TARGET_ARMV7EM
    if (sched_ctx.current && sched_ctx.current != prev) {
        arch_mpu_set_stack_guard(sched_ctx.current->stack_base);
    }
#endif
#if ENABLE_STACK_GUARD
    if (prev && !arch_stack_guard_check(prev->stack_base, current_sp)) {
        sched_overflow_notify(prev);
    }
#endif
    return sched_ctx.current ? sched_ctx.current->stack_ptr : (uint32_t *)0;
}
