/**
 * @file kernel/src/sched.c
 * @brief Priority-based preemptive task scheduler, sleep timer list, and wait queues.
 */

#include "sched.h"
#include "arch.h"
#include "errno.h"

_Static_assert(offsetof(task_t, stack_ptr) == 0,
               "stack_ptr must be the first member of task_t");

/** @brief Lowest scheduler priority level, permanently assigned to the idle task. */
#define IDLE_PRIORITY      ((uint8_t)(MAX_PRIORITIES - 1))
/** @brief Task flag bit indicating resources and slot are reclaimed immediately on exit. */
#define TASK_FLAG_DETACHED 0x01u
/** @brief Task flag bit indicating the TCB and stack are caller-supplied static storage. */
#define TASK_FLAG_STATIC   0x02u

/** @brief Table of active TCB pointers indexed by slot ID (0..MAX_TASKS-1; slot 0 is idle). Protected by arch_irq_lock(). */
static task_t  *task_slots[MAX_TASKS];
/** @brief Static TCB for the system idle task (slot 0, IDLE_PRIORITY). Protected by arch_irq_lock(). */
static task_t   idle_task;
/** @brief Aligned stack buffer for idle_task (IDLE_STACK_SIZE bytes, >= 256). */
static uint8_t  idle_stack[IDLE_STACK_SIZE] __attribute__((aligned(TASK_STACK_ALIGN)));

#if MAX_DYNAMIC_TASKS > 0
/** @brief Pool of dynamically allocated TCBs (0..MAX_DYNAMIC_TASKS-1; TASK_UNUSED if free). Protected by arch_irq_lock(). */
static task_t   dyn_tasks[MAX_DYNAMIC_TASKS];
/** @brief Aligned default stacks (DEFAULT_STACK_SIZE bytes each) for dyn_tasks[] when stack_addr is NULL. Protected by arch_irq_lock(). */
static uint8_t  default_stacks[MAX_DYNAMIC_TASKS][DEFAULT_STACK_SIZE]
                __attribute__((aligned(TASK_STACK_ALIGN)));
#endif

/** @brief Priority bitmap where bit p (0..MAX_PRIORITIES-2) is 1 iff ready_head[p] != TASK_NONE. Protected by arch_irq_lock(). */
static uint32_t ready_mask;
/** @brief Per-priority FIFO ready-queue head task IDs (0..MAX_TASKS-1, or TASK_NONE). Protected by arch_irq_lock(). */
static uint8_t  ready_head[MAX_PRIORITIES - 1];
/** @brief Per-priority FIFO ready-queue tail task IDs (0..MAX_TASKS-1, or TASK_NONE). Protected by arch_irq_lock(). */
static uint8_t  ready_tail[MAX_PRIORITIES - 1];
/** @brief Head task ID of the wake-tick-ordered sleep list (0..MAX_TASKS-1, or TASK_NONE). Protected by arch_irq_lock(). */
static uint8_t  sleep_head;
/** @brief Currently executing task TCB (NULL before sched_start()). Protected by arch_irq_lock() or PendSV. */
task_t         *sched_current_task;
/** @brief Task TCB queued for deferred PendSV context switch (NULL if none or on host). Protected by arch_irq_lock(). */
task_t         *sched_pending_next_task;
/** @brief Monotonic OS tick counter (in ticks at TICK_HZ, modulo 2^32). Protected by arch_irq_lock() / tick ISR. */
volatile uint32_t sched_tick_count;
/** @brief Number of live user tasks (0..MAX_TASKS-1, excluding idle_task). Protected by arch_irq_lock(). */
static uint16_t active_user_tasks;
/** @brief Fallback errno storage used before sched_start() or when ENABLE_TASK_ERRNO == 0. */
static int      boot_errno;

#if MAX_TASKS <= 32
/** @brief Bitmask of free user task slots (bits 1..MAX_TASKS-1; 1 = free). Protected by arch_irq_lock(). */
static uint32_t free_slots_mask;
#endif
#if MAX_DYNAMIC_TASKS > 0 && MAX_DYNAMIC_TASKS <= 32
/** @brief Bitmask of free dynamic TCBs in dyn_tasks[] (bits 0..MAX_DYNAMIC_TASKS-1; 1 = free). Protected by arch_irq_lock(). */
static uint32_t free_dyn_mask;
#endif
#if SCHED_ROUND_ROBIN && SCHED_RR_TICKS > 1
_Static_assert(SCHED_RR_TICKS <= 255, "SCHED_RR_TICKS must fit in uint8_t");
/** @brief Remaining OS ticks in the current task's round-robin time slice. Protected by arch_irq_lock() / tick ISR. */
static uint8_t  rr_ticks;
#endif

/**
 * @brief Checks whether modular 32-bit tick counter @p now has reached @p target.
 * @param now    Current tick count.
 * @param target Target tick count.
 * @return Non-zero if @p now >= @p target modulo 2^32 (for deltas < 2^31), 0 otherwise.
 */
static int ticks_reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

/**
 * @brief Appends @p task to the tail of the doubly linked queue `[head, tail]`.
 * @param head Pointer to queue head slot index (`TASK_NONE` when empty).
 * @param tail Pointer to queue tail slot index (`TASK_NONE` when empty).
 * @param task Task to append (must have valid `id` and not be on another list).
 * @pre Caller holds arch_irq_lock().
 */
static void list_append(uint8_t *head, uint8_t *tail, task_t *task)
{
    uint8_t id = task->id;
    uint8_t old_tail = *tail;
    task->next = TASK_NONE;
    task->prev = old_tail;
    if (old_tail != TASK_NONE) {
        task_slots[old_tail]->next = id;
    } else {
        *head = id;
    }
    *tail = id;
}

/**
 * @brief Appends a user task to the tail of its priority ready queue and sets its ready_mask bit.
 * @param task User task to enqueue (must have valid id and priority < IDLE_PRIORITY).
 * @pre Caller holds arch_irq_lock() and @p task is not currently on any list.
 */
static void ready_enqueue(task_t *task)
{
    uint8_t prio = task->priority;
    list_append(&ready_head[prio], &ready_tail[prio], task);
    ready_mask |= (1u << prio);
}

/**
 * @brief Removes a task from its priority ready queue and clears its ready_mask bit if empty.
 * @param task Task to unlink from ready_head/ready_tail.
 * @pre Caller holds arch_irq_lock() and @p task is currently queued on its priority ready list.
 */
static void ready_dequeue(task_t *task)
{
    uint8_t prio = task->priority;
    if (task->prev != TASK_NONE) {
        task_slots[task->prev]->next = task->next;
    } else {
        ready_head[prio] = task->next;
    }
    if (task->next != TASK_NONE) {
        task_slots[task->next]->prev = task->prev;
    } else {
        ready_tail[prio] = task->prev;
    }
    task->next = TASK_NONE;
    task->prev = TASK_NONE;
    if (ready_head[prio] == TASK_NONE) {
        ready_mask &= ~(1u << prio);
    }
}

/**
 * @brief Inserts a task into the doubly linked sleep list sorted ascending by wake_tick.
 * @param task      Task entering TASK_SLEEPING state.
 * @param wake_tick Target OS tick count at which @p task becomes eligible to wake.
 * @pre Caller holds arch_irq_lock().
 */
static void sleep_insert(task_t *task, uint32_t wake_tick)
{
    uint8_t id = task->id;
    task->wake_tick = wake_tick;
    task->prev = TASK_NONE;
    task->next = TASK_NONE;

    if (sleep_head == TASK_NONE ||
        ticks_reached(task_slots[sleep_head]->wake_tick, wake_tick)) {
        task->next = sleep_head;
        if (sleep_head != TASK_NONE) {
            task_slots[sleep_head]->prev = id;
        }
        sleep_head = id;
        return;
    }

    task_t *cur = task_slots[sleep_head];
    while (cur->next != TASK_NONE &&
           !ticks_reached(task_slots[cur->next]->wake_tick, wake_tick)) {
        cur = task_slots[cur->next];
    }
    task->next = cur->next;
    task->prev = cur->id;
    if (cur->next != TASK_NONE) {
        task_slots[cur->next]->prev = id;
    }
    cur->next = id;
}

/**
 * @brief Wakes all sleeping tasks whose wake_tick has been reached at @p now.
 * @param now Current OS tick count.
 * @pre Caller holds arch_irq_lock().
 */
static void sleep_wake_due(uint32_t now)
{
    while (sleep_head != TASK_NONE &&
           ticks_reached(now, task_slots[sleep_head]->wake_tick)) {
        task_t *task = task_slots[sleep_head];
        sleep_head = task->next;
        if (sleep_head != TASK_NONE) {
            task_slots[sleep_head]->prev = TASK_NONE;
        }
        task->next = TASK_NONE;
        task->prev = TASK_NONE;
        task->state = TASK_READY;
        ready_enqueue(task);
    }
}

/**
 * @brief Synchronizes sched_tick_count and wakes due sleepers on poll-driven host targets.
 * @pre Caller holds arch_irq_lock().
 * @note No-op on interrupt-driven targets where sched_tick_isr() drives sched_tick_count.
 */
static void sync_ticks(void)
{
#if TARGET_HOST
    sched_tick_count = arch_tick_now();
    sleep_wake_due(sched_tick_count);
#endif
}

/**
 * @brief Marks @p next `TASK_RUNNING` and switches or pends a context switch from @p prev.
 * @param prev Outgoing task TCB.
 * @param next Incoming task TCB (already dequeued from ready queues).
 * @pre Caller holds arch_irq_lock().
 */
static void switch_to_locked(task_t *prev, task_t *next)
{
    next->state = TASK_RUNNING;
    if (next == prev) {
        return;
    }

#if SCHED_ROUND_ROBIN && SCHED_RR_TICKS > 1
    rr_ticks = SCHED_RR_TICKS;
#endif
#if TARGET_HOST
    sched_current_task = next;
    arch_switch_context(&prev->stack_ptr, next->stack_ptr);
#else
    sched_pending_next_task = next;
    arch_yield();
#endif
}

#if ENABLE_TASK_JOIN
/**
 * @brief Wakes a blocked task waiting in sched_task_join() on @p task, if present.
 * @param task Exiting task whose joiner field is inspected and cleared.
 * @pre Caller holds arch_irq_lock().
 */
static void wake_joiner(task_t *task)
{
    if (task->joiner != TASK_NONE) {
        task_t *joiner = task_slots[task->joiner];
        task->joiner = TASK_NONE;
        if (joiner && joiner->state == TASK_BLOCKED) {
            joiner->state = TASK_READY;
            ready_enqueue(joiner);
        }
    }
}
#endif

#if ENABLE_STACK_GUARD
__attribute__((weak)) void sched_on_stack_overflow(task_t *task)
{
    (void)task;
#if TARGET_HOST
    __builtin_trap();
#else
    arch_stop_scheduler();
#endif
}
#endif

/**
 * @brief Selects the highest-priority ready task and switches or pends a context switch.
 * @pre Caller holds arch_irq_lock().
 * @note On host, arch_switch_context() swaps immediately; on ARM, arch_yield() pends PendSV
 *       which completes the switch once interrupts are unlocked.
 */
static void sched_reschedule_locked(void)
{
    if (sleep_head != TASK_NONE) {
        sync_ticks();
    }

    task_t *prev = sched_current_task;
    if (!prev) {
        return;
    }

#if ENABLE_STACK_GUARD && TARGET_HOST
    if (!arch_stack_guard_check(prev->stack_base, prev->stack_ptr)) {
        sched_on_stack_overflow(prev);
    }
#endif

    if (ready_mask == 0u) {
        if (prev->state == TASK_RUNNING) {
            return;
        }
        switch_to_locked(prev, &idle_task);
        return;
    }

    uint32_t prio = arch_count_trailing_zeros32(ready_mask);
    if (prev->state == TASK_RUNNING) {
        if (prio
#if SCHED_ROUND_ROBIN
                >
#else
                >=
#endif
                prev->priority) {
            return;
        }
        prev->state = TASK_READY;
        if (prev != &idle_task) {
            ready_enqueue(prev);
        }
    }

    task_t *next = task_slots[ready_head[prio]];
    ready_dequeue(next);
    switch_to_locked(prev, next);
}

/**
 * @brief Weak hook invoked immediately before the idle task enters arch_idle_sleep().
 * @note Overridden by the OS layer when ENABLE_SLEEP_HOOKS == 1; standalone tests use this no-op.
 */
__attribute__((weak)) void sched_on_sleep_enter(void) {}
/**
 * @brief Weak hook invoked immediately after the idle task returns from arch_idle_sleep().
 * @note Overridden by the OS layer when ENABLE_SLEEP_HOOKS == 1; standalone tests use this no-op.
 */
__attribute__((weak)) void sched_on_sleep_exit(void) {}

/**
 * @brief Entry routine for the permanently resident idle task (slot 0, IDLE_PRIORITY).
 * @param arg Unused argument.
 * @return Never returns under normal execution (NULL fallback unreachable).
 * @note On TARGET_HOST, exits the scheduler via arch_stop_scheduler() once active_user_tasks == 0
 *       and no sleeping tasks remain.
 */
static void *idle_entry(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t key = arch_irq_lock();
        sync_ticks();

#if TARGET_HOST
        if (active_user_tasks == 0 && sleep_head == TASK_NONE) {
            arch_irq_unlock(key);
            arch_stop_scheduler();
        }
#endif

        if (ready_mask != 0u) {
            sched_reschedule_locked();
            arch_irq_unlock(key);
            continue;
        }

#if TARGET_HOST
        uint32_t wait_ticks = 10u;
        if (sleep_head != TASK_NONE) {
            int32_t diff = (int32_t)(task_slots[sleep_head]->wake_tick - sched_tick_count);
            wait_ticks = diff > 0 ? (uint32_t)diff : 1u;
        }
#else
        uint32_t wait_ticks = 0u;
#endif
        arch_irq_unlock(key);
#if ENABLE_SLEEP_HOOKS
        sched_on_sleep_enter();
#endif
        arch_idle_sleep(wait_ticks);
#if ENABLE_SLEEP_HOOKS
        sched_on_sleep_exit();
#endif
    }
    return NULL;
}

/**
 * @brief Allocates the first unoccupied user slot in task_slots[1..MAX_TASKS-1].
 * @return Slot index in [1, MAX_TASKS - 1], or TASK_NONE if all user slots are in use.
 * @pre Caller holds arch_irq_lock().
 */
static uint8_t alloc_task_slot(void)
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
        if (task_slots[i] == NULL) {
            return i;
        }
    }
    return TASK_NONE;
#endif
}

#if MAX_DYNAMIC_TASKS > 0
/**
 * @brief Allocates a free dynamic TCB index from dyn_tasks[].
 * @return Index in [0, MAX_DYNAMIC_TASKS - 1], or TASK_NONE if pool is full.
 * @pre Caller holds arch_irq_lock().
 */
static uint8_t alloc_dyn_idx(void)
{
#if MAX_DYNAMIC_TASKS <= 32
    if (free_dyn_mask == 0u) {
        return TASK_NONE;
    }
    uint8_t idx = (uint8_t)arch_count_trailing_zeros32(free_dyn_mask);
    free_dyn_mask &= ~(1u << idx);
    return idx;
#else
    for (uint8_t i = 0; i < MAX_DYNAMIC_TASKS; i++) {
        if (dyn_tasks[i].state == TASK_UNUSED) {
            return i;
        }
    }
    return TASK_NONE;
#endif
}
#endif

/**
 * @brief Reclaims a task's slot in task_slots[], marks it TASK_UNUSED, and frees dynamic TCBs.
 * @param t Task TCB to reclaim (must have valid id in [1, MAX_TASKS - 1]).
 * @pre Caller holds arch_irq_lock().
 */
static void free_task_slot_and_tcb(task_t *t)
{
    uint8_t id = t->id;
    task_slots[id] = NULL;
    t->state = TASK_UNUSED;
#if MAX_TASKS <= 32
    free_slots_mask |= (1u << id);
#endif
#if MAX_DYNAMIC_TASKS > 0 && MAX_DYNAMIC_TASKS <= 32
    if (!(t->flags & TASK_FLAG_STATIC)) {
        uint32_t idx = (uint32_t)(t - dyn_tasks);
        free_dyn_mask |= (1u << idx);
    }
#endif
}

/**
 * @brief Initializes a TCB and its stack frame and registers it in task_slots[].
 * @param tcb         TCB storage to populate.
 * @param slot_id     Slot index in task_slots[] (`0` for idle, `1..MAX_TASKS-1` for user).
 * @param stack_addr  Base address of the task stack buffer.
 * @param stack_bytes Size of @p stack_addr in bytes.
 * @param priority    Initial task priority (`0..IDLE_PRIORITY`).
 * @param flags       Bitmask of TASK_FLAG_DETACHED / TASK_FLAG_STATIC.
 * @param entry       Task entry function.
 * @param arg         Opaque argument passed to @p entry.
 * @pre Caller holds arch_irq_lock() (or is in sched_init()) and @p slot_id is reserved.
 */
static void task_setup(task_t *tcb, uint8_t slot_id,
                       void *stack_addr, size_t stack_bytes,
                       uint8_t priority, uint8_t flags,
                       void *(*entry)(void *), void *arg)
{
    task_slots[slot_id] = tcb;
    tcb->id             = slot_id;
    tcb->wake_tick      = 0;
#if ENABLE_TASK_ERRNO
    tcb->task_errno     = 0;
#endif
    tcb->priority       = priority;
#if MUTEX_PRIORITY_INHERIT
    tcb->base_priority  = priority;
#endif
    tcb->flags          = flags;
    tcb->next           = TASK_NONE;
    tcb->prev           = TASK_NONE;
#if ENABLE_TASK_JOIN
    tcb->joiner         = TASK_NONE;
#endif
#if ENABLE_STACK_GUARD || HAS_MPU
    tcb->stack_base     = stack_addr;
#endif
    tcb->stack_ptr      = arch_stack_init(stack_addr, stack_bytes,
                                          entry, arg,
                                          (void (*)(void *))sched_task_exit);
#if ENABLE_STACK_GUARD
    arch_stack_guard_init(stack_addr, stack_bytes);
#endif
    tcb->state          = TASK_READY;
}

/**
 * @brief Initializes a user TCB, enqueues it ready, and preempts if higher priority than current.
 * @param tcb         Caller-provided or pooled TCB to initialize.
 * @param slot_id     Allocated slot index in task_slots[1..MAX_TASKS-1].
 * @param stack_addr  Base address of the task stack buffer.
 * @param stack_bytes Size of @p stack_addr in bytes (>= 512).
 * @param priority    Task priority (< IDLE_PRIORITY).
 * @param flags       Bitmask of TASK_FLAG_DETACHED / TASK_FLAG_STATIC.
 * @param entry       Task entry function.
 * @param arg         Opaque argument passed to @p entry.
 * @param out_id      Optional output pointer receiving @p slot_id.
 * @pre Caller holds arch_irq_lock() and @p slot_id is reserved.
 */
static void task_init_and_schedule(task_t *tcb, uint8_t slot_id,
                                   void *stack_addr, size_t stack_bytes,
                                   uint8_t priority, uint8_t flags,
                                   void *(*entry)(void *), void *arg,
                                   uint16_t *out_id)
{
    task_setup(tcb, slot_id, stack_addr, stack_bytes, priority, flags, entry, arg);
    active_user_tasks++;
    ready_enqueue(tcb);

    if (out_id) {
        *out_id = slot_id;
    }

    if (sched_current_task && tcb->priority < sched_current_task->priority) {
        sched_reschedule_locked();
    }
}

void sched_init(void)
{
    arch_init();
    ready_mask = 0;
    sleep_head = TASK_NONE;
    sched_current_task = NULL;
    sched_pending_next_task = NULL;
    sched_tick_count = 0;
    active_user_tasks = 0;
    boot_errno = 0;
#if MAX_TASKS <= 32
    free_slots_mask = (0xFFFFFFFFu >> (32u - MAX_TASKS)) & ~1u;
#endif
#if MAX_DYNAMIC_TASKS > 0 && MAX_DYNAMIC_TASKS <= 32
    free_dyn_mask = 0xFFFFFFFFu >> (32u - MAX_DYNAMIC_TASKS);
#endif
#if SCHED_ROUND_ROBIN && SCHED_RR_TICKS > 1
    rr_ticks = SCHED_RR_TICKS;
#endif

    for (uint16_t i = 0; i < MAX_PRIORITIES - 1; i++) {
        ready_head[i] = TASK_NONE;
        ready_tail[i] = TASK_NONE;
    }

    for (uint16_t i = 0; i < MAX_TASKS; i++) {
        task_slots[i] = NULL;
    }

#if MAX_DYNAMIC_TASKS > 0
    for (uint16_t i = 0; i < MAX_DYNAMIC_TASKS; i++) {
        dyn_tasks[i].state = TASK_UNUSED;
    }
#endif

    /* Slot 0 is permanently reserved for the idle task (kept out of ready_mask). */
    task_setup(&idle_task, 0u, idle_stack, IDLE_STACK_SIZE, IDLE_PRIORITY,
               TASK_FLAG_DETACHED | TASK_FLAG_STATIC, idle_entry, NULL);
}

void sched_start(void)
{
    uint32_t key = arch_irq_lock();
    task_t *first = &idle_task;
    if (ready_mask != 0u) {
        uint32_t prio = arch_count_trailing_zeros32(ready_mask);
        first = task_slots[ready_head[prio]];
        ready_dequeue(first);
    }
    first->state = TASK_RUNNING;
    sched_current_task = first;
#if HAS_MPU && TARGET_ARMV7EM
    arch_mpu_set_stack_guard(first->stack_base);
#endif
    /* Release lock before launch; arch_start_first_task() enables IRQs for the first task. */
    arch_irq_unlock(key);

    arch_start_first_task(first->stack_ptr);
}

int sched_task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes,
                             uint8_t priority, uint8_t detached,
                             void *(*entry)(void *), void *arg, uint16_t *out_id)
{
    if (!tcb || !stack_addr || stack_bytes < 512u || !entry || priority >= IDLE_PRIORITY
#if HAS_MPU
        || (((uintptr_t)stack_addr & 31u) != 0u)
#endif
    ) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    uint8_t slot_id = alloc_task_slot();
    if (slot_id == TASK_NONE) {
        arch_irq_unlock(key);
        return EAGAIN;
    }

    uint8_t flags = (uint8_t)(TASK_FLAG_STATIC | (detached ? TASK_FLAG_DETACHED : 0u));
    task_init_and_schedule(tcb, slot_id, stack_addr, stack_bytes, priority,
                           flags, entry, arg, out_id);
    arch_irq_unlock(key);
    return 0;
}

int sched_task_create(uint16_t *out_id, void *stack_addr, size_t stack_bytes,
                      uint8_t priority, uint8_t detached,
                      void *(*entry)(void *), void *arg)
{
#if MAX_DYNAMIC_TASKS > 0
    if (!entry || priority >= IDLE_PRIORITY) {
        return EINVAL;
    }
    if (stack_addr && (stack_bytes < 512u
#if HAS_MPU
                       || (((uintptr_t)stack_addr & 31u) != 0u)
#endif
        )) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    uint8_t dyn_idx = alloc_dyn_idx();
    if (dyn_idx == TASK_NONE) {
        arch_irq_unlock(key);
        return EAGAIN;
    }

    uint8_t slot_id = alloc_task_slot();
    if (slot_id == TASK_NONE) {
#if MAX_DYNAMIC_TASKS <= 32
        free_dyn_mask |= (1u << dyn_idx);
#endif
        arch_irq_unlock(key);
        return EAGAIN;
    }

    task_t *tcb = &dyn_tasks[dyn_idx];
    if (!stack_addr) {
        stack_addr  = default_stacks[dyn_idx];
        stack_bytes = DEFAULT_STACK_SIZE;
    }

    uint8_t flags = detached ? TASK_FLAG_DETACHED : 0u;
    task_init_and_schedule(tcb, slot_id, stack_addr, stack_bytes, priority,
                           flags, entry, arg, out_id);
    arch_irq_unlock(key);
    return 0;
#else
    (void)out_id;
    (void)stack_addr;
    (void)stack_bytes;
    (void)priority;
    (void)detached;
    (void)entry;
    (void)arg;
    return EAGAIN;
#endif
}

_Noreturn void sched_task_exit(void *exit_value)
{
    uint32_t key = arch_irq_lock();
    task_t *self = sched_current_task;
    active_user_tasks--;

#if ENABLE_TASK_JOIN
    if (self->flags & TASK_FLAG_DETACHED) {
        free_task_slot_and_tcb(self);
    } else {
        self->exit_value = exit_value;
        self->state = TASK_DEAD;
        wake_joiner(self);
    }
#else
    (void)exit_value;
    free_task_slot_and_tcb(self);
#endif

    /* On ARM, PendSV runs immediately after arch_irq_unlock() switches off this exiting task. */
    sched_reschedule_locked();
    arch_irq_unlock(key);
    for (;;) {
        arch_idle_sleep(100u);
    }
}

int sched_task_join(uint16_t id, void **out_value)
{
#if ENABLE_TASK_JOIN
    if (id == 0 || id >= MAX_TASKS) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    task_t *target = task_slots[id];
    if (!target || target == sched_current_task || target->state == TASK_UNUSED ||
        (target->flags & TASK_FLAG_DETACHED)) {
        arch_irq_unlock(key);
        return EINVAL;
    }

    if (target->state != TASK_DEAD) {
        if (target->joiner != TASK_NONE) {
            arch_irq_unlock(key);
            return EINVAL;
        }
        /* Suspend under IRQ lock until wake_joiner() readies us when target exits. */
        target->joiner = sched_current_task->id;
        sched_current_task->state = TASK_BLOCKED;
        sched_reschedule_locked();
    }

    if (out_value) {
        *out_value = target->exit_value;
    }
    free_task_slot_and_tcb(target);
    arch_irq_unlock(key);
    return 0;
#else
    (void)id;
    (void)out_value;
    return ENOSYS;
#endif
}

int sched_task_detach(uint16_t id)
{
    if (id == 0 || id >= MAX_TASKS) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    task_t *target = task_slots[id];
    if (!target || target->state == TASK_UNUSED) {
        arch_irq_unlock(key);
        return EINVAL;
    }

#if ENABLE_TASK_JOIN
    if (target->joiner != TASK_NONE) {
        arch_irq_unlock(key);
        return EBUSY;
    }
    if (target->state == TASK_DEAD) {
        free_task_slot_and_tcb(target);
    } else {
        target->flags |= TASK_FLAG_DETACHED;
    }
#else
    target->flags |= TASK_FLAG_DETACHED;
#endif
    arch_irq_unlock(key);
    return 0;
}

void sched_yield(void)
{
    uint32_t key = arch_irq_lock();
    sched_reschedule_locked();
    arch_irq_unlock(key);
}

void sched_sleep_ticks(uint32_t ticks)
{
    if (ticks == 0) {
        sched_yield();
        return;
    }
    uint32_t key = arch_irq_lock();
    sync_ticks();
    sched_current_task->state = TASK_SLEEPING;
    sleep_insert(sched_current_task, sched_tick_count + ticks);
    sched_reschedule_locked();
    arch_irq_unlock(key);
}

task_t *sched_task(uint8_t id)
{
    return (id < MAX_TASKS) ? task_slots[id] : NULL;
}

void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key)
{
    task_t *self = sched_current_task;
    list_append(head, tail, self);
    self->state = TASK_BLOCKED;

    /* Caller holds arch_irq_lock(); yield CPU now and restore irq_key only after wakeup. */
    sched_reschedule_locked();
    arch_irq_unlock(irq_key);
}

/**
 * @brief Pops the head task from [head, tail], marks it TASK_READY, and enqueues it.
 * @param head Pointer to wait queue head slot index.
 * @param tail Pointer to wait queue tail slot index.
 * @return Pointer to the woken task, or NULL if the wait queue was empty.
 * @pre Caller holds arch_irq_lock().
 */
static task_t *wait_wake_one_locked(uint8_t *head, uint8_t *tail)
{
    if (*head == TASK_NONE) {
        return NULL;
    }

    task_t *task = task_slots[*head];
    *head = task->next;
    if (*head != TASK_NONE) {
        task_slots[*head]->prev = TASK_NONE;
    } else {
        *tail = TASK_NONE;
    }
    task->next = TASK_NONE;
    task->prev = TASK_NONE;
    task->state = TASK_READY;
    ready_enqueue(task);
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
        sched_reschedule_locked();
    }
    return 1;
}

int sched_wait_wake_all(uint8_t *head, uint8_t *tail)
{
    int woken = 0;
    int preempt = 0;
    while (*head != TASK_NONE) {
        task_t *task = task_slots[*head];
        *head = task->next;
        task->next = TASK_NONE;
        task->prev = TASK_NONE;
        task->state = TASK_READY;
        ready_enqueue(task);
        if (sched_current_task && task->priority < sched_current_task->priority) {
            preempt = 1;
        }
        woken++;
    }
    *tail = TASK_NONE;
    if (preempt) {
        sched_reschedule_locked();
    }
    return woken;
}

void sched_set_priority(task_t *task, uint8_t priority)
{
    if (!task || task == &idle_task || task->priority == priority || priority >= IDLE_PRIORITY) {
        return;
    }
    if (task->state == TASK_READY) {
        ready_dequeue(task);
        task->priority = priority;
        ready_enqueue(task);
    } else {
        task->priority = priority;
    }
}

void sched_tick_isr(void)
{
    uint32_t key = arch_irq_lock();
    sched_tick_count++;
    sleep_wake_due(sched_tick_count);

    task_t *prev = sched_current_task;
    if (prev && ready_mask != 0u) {
        uint32_t highest = arch_count_trailing_zeros32(ready_mask);
#if !TARGET_HOST
        if (sched_pending_next_task != NULL) {
            if (highest < sched_pending_next_task->priority) {
                task_t *old_next = sched_pending_next_task;
                old_next->state = TASK_READY;
                if (old_next != &idle_task) {
                    ready_enqueue(old_next);
                }
                task_t *next = task_slots[ready_head[highest]];
                ready_dequeue(next);
                next->state = TASK_RUNNING;
                sched_pending_next_task = next;
                arch_yield();
            }
            arch_irq_unlock(key);
            return;
        }
#endif
        int do_switch = (highest < prev->priority);
#if SCHED_ROUND_ROBIN
        if (!do_switch && highest == prev->priority) {
#if SCHED_RR_TICKS > 1
            if (--rr_ticks == 0u) {
                rr_ticks = SCHED_RR_TICKS;
                do_switch = 1;
            }
#else
            do_switch = 1;
#endif
        }
#endif
        if (do_switch && prev->state == TASK_RUNNING) {
            prev->state = TASK_READY;
            if (prev != &idle_task) {
                ready_enqueue(prev);
            }
            task_t *next = task_slots[ready_head[highest]];
            ready_dequeue(next);
            switch_to_locked(prev, next);
        }
    }
    arch_irq_unlock(key);
}

uint32_t *arch_prepare_next_task(uint32_t *current_sp)
{
    /* Invoked from PendSV_Handler with BASEPRI masked: save outgoing PSP and commit sched_pending_next_task. */
    task_t *prev = sched_current_task;
    if (prev) {
        prev->stack_ptr = current_sp;
    }
    if (sched_pending_next_task) {
        sched_current_task = sched_pending_next_task;
        sched_pending_next_task = NULL;
    }
#if HAS_MPU && TARGET_ARMV7EM
    if (sched_current_task) {
        arch_mpu_set_stack_guard(sched_current_task->stack_base);
    }
#endif
#if ENABLE_STACK_GUARD
    if (prev && !arch_stack_guard_check(prev->stack_base, current_sp)) {
        sched_on_stack_overflow(prev);
    }
#endif
    return sched_current_task ? sched_current_task->stack_ptr : current_sp;
}

int *errno_location(void)
{
#if ENABLE_TASK_ERRNO
    return sched_current_task ? &sched_current_task->task_errno : &boot_errno;
#else
    return &boot_errno;
#endif
}
