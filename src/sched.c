#include "sched.h"
#include "arch.h"
#include "errno.h"

#define IDLE_PRIORITY ((uint8_t)(MAX_PRIORITIES - 1))

static task_t   tasks[MAX_TASKS];
static uint8_t  default_stacks[MAX_TASKS][DEFAULT_STACK_SIZE]
                __attribute__((aligned(16)));

static uint32_t ready_mask;
static task_t  *ready_head[MAX_PRIORITIES];
static task_t  *ready_tail[MAX_PRIORITIES];
static task_t  *sleep_head;
static task_t  *current_task;
static task_t  *pending_next_task;
static uint32_t tick_count;
static uint16_t active_user_tasks;
static int      boot_errno;

static int ticks_reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

static void ready_enqueue(task_t *task)
{
    uint8_t prio = task->priority;
    task->next = NULL;
    task->prev = ready_tail[prio];
    if (ready_tail[prio]) {
        ready_tail[prio]->next = task;
    } else {
        ready_head[prio] = task;
    }
    ready_tail[prio] = task;
    ready_mask |= (1u << prio);
}

static void ready_dequeue(task_t *task)
{
    uint8_t prio = task->priority;
    if (task->prev) {
        task->prev->next = task->next;
    } else {
        ready_head[prio] = task->next;
    }
    if (task->next) {
        task->next->prev = task->prev;
    } else {
        ready_tail[prio] = task->prev;
    }
    task->next = NULL;
    task->prev = NULL;
    if (!ready_head[prio]) {
        ready_mask &= ~(1u << prio);
    }
}

static void sleep_insert(task_t *task, uint32_t wake_tick)
{
    task->wake_tick = wake_tick;
    task->prev = NULL;
    task->next = NULL;

    if (!sleep_head || ticks_reached(sleep_head->wake_tick, wake_tick)) {
        task->next = sleep_head;
        if (sleep_head) {
            sleep_head->prev = task;
        }
        sleep_head = task;
        return;
    }

    task_t *cur = sleep_head;
    while (cur->next && !ticks_reached(cur->next->wake_tick, wake_tick)) {
        cur = cur->next;
    }
    task->next = cur->next;
    task->prev = cur;
    if (cur->next) {
        cur->next->prev = task;
    }
    cur->next = task;
}

static void sleep_wake_due(uint32_t now)
{
    while (sleep_head && ticks_reached(now, sleep_head->wake_tick)) {
        task_t *task = sleep_head;
        sleep_head = task->next;
        if (sleep_head) {
            sleep_head->prev = NULL;
        }
        task->next = NULL;
        task->prev = NULL;
        task->state = TASK_READY;
        ready_enqueue(task);
    }
}

static void sync_ticks(void)
{
#if TARGET_HOST
    tick_count = arch_tick_now();
    sleep_wake_due(tick_count);
#endif
}

static task_t *pick_highest_ready(void)
{
    uint32_t prio = arch_count_trailing_zeros32(ready_mask);
    return ready_head[prio];
}

static void wake_joiner(task_t *task)
{
    if (task->joiner && task->joiner->state == TASK_BLOCKED) {
        task_t *joiner = task->joiner;
        task->joiner = NULL;
        joiner->state = TASK_READY;
        ready_enqueue(joiner);
    }
}

static void sched_reschedule_locked(void)
{
    sync_ticks();

    task_t *prev = current_task;
    if (!prev) {
        return;
    }

    if (prev->state == TASK_RUNNING) {
        prev->state = TASK_READY;
        ready_enqueue(prev);
    }

    task_t *next = pick_highest_ready();
    ready_dequeue(next);
    next->state = TASK_RUNNING;

    if (next == prev) {
        return;
    }

#if TARGET_HOST
    current_task = next;
    arch_switch_context(&prev->stack_ptr, next->stack_ptr);
#else
    pending_next_task = next;
    arch_yield();
#endif
}

__attribute__((weak)) void sched_on_sleep_enter(void) {}
__attribute__((weak)) void sched_on_sleep_exit(void) {}

static void *idle_entry(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t key = arch_irq_lock();
        sync_ticks();

#if TARGET_HOST
        if (active_user_tasks == 0 && !sleep_head) {
            arch_irq_unlock(key);
            arch_stop_scheduler();
        }
#endif

        uint32_t non_idle_mask = ready_mask & ~(1u << IDLE_PRIORITY);
        if (non_idle_mask != 0) {
            sched_reschedule_locked();
            arch_irq_unlock(key);
            continue;
        }

        uint32_t wait_ticks = 10u;
        if (sleep_head) {
            int32_t diff = (int32_t)(sleep_head->wake_tick - tick_count);
            wait_ticks = diff > 0 ? (uint32_t)diff : 1u;
        }
        arch_irq_unlock(key);
#if ENABLE_SLEEP_HOOKS
        sched_on_sleep_enter();
#endif
        arch_idle_sleep(wait_ticks);
#if ENABLE_SLEEP_HOOKS
        sched_on_sleep_exit();
#endif
        sched_yield();
    }
    return NULL;
}

static void task_exit_trampoline(void)
{
    sched_task_exit(NULL);
}

static void task_entry_trampoline(void *raw_task)
{
    task_t *task = (task_t *)raw_task;
    void *ret = task->entry(task->arg);
    sched_task_exit(ret);
}

void sched_init(void)
{
    arch_init();
    ready_mask = 0;
    sleep_head = NULL;
    current_task = NULL;
    pending_next_task = NULL;
    tick_count = 0;
    active_user_tasks = 0;
    boot_errno = 0;

    for (uint16_t i = 0; i < MAX_PRIORITIES; i++) {
        ready_head[i] = NULL;
        ready_tail[i] = NULL;
    }

    for (uint16_t i = 0; i < MAX_TASKS; i++) {
        tasks[i].id         = i;
        tasks[i].state      = TASK_UNUSED;
        tasks[i].stack_base = NULL;
        tasks[i].next       = NULL;
        tasks[i].prev       = NULL;
        tasks[i].joiner     = NULL;
        tasks[i].task_errno = 0;
    }

    /* Slot 0 is permanently reserved for the idle task. */
    task_t *idle = &tasks[0];
    idle->priority    = IDLE_PRIORITY;
#if MUTEX_PRIORITY_INHERIT
    idle->base_priority = IDLE_PRIORITY;
#endif
    idle->detached    = 1;
    idle->entry       = idle_entry;
    idle->arg         = NULL;
    idle->stack_base  = default_stacks[0];
    idle->stack_bytes = DEFAULT_STACK_SIZE;
    idle->stack_ptr   = arch_stack_init(idle->stack_base, idle->stack_bytes,
                                        task_entry_trampoline, idle,
                                        task_exit_trampoline);
    idle->state       = TASK_READY;
    ready_enqueue(idle);
}

void sched_start(void)
{
    uint32_t key = arch_irq_lock();
    task_t *first = pick_highest_ready();
    ready_dequeue(first);
    first->state = TASK_RUNNING;
    current_task = first;
    arch_irq_unlock(key);

    arch_start_first_task(first->stack_ptr);
}

int sched_task_create(uint16_t *out_id, void *stack_addr, size_t stack_bytes,
                      uint8_t priority, uint8_t detached,
                      void *(*entry)(void *), void *arg)
{
    if (!entry || priority >= IDLE_PRIORITY) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    task_t *slot = NULL;
    for (uint16_t i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) {
            slot = &tasks[i];
            break;
        }
    }

    if (!slot) {
        arch_irq_unlock(key);
        return EAGAIN;
    }

    if (!stack_addr) {
        stack_addr  = default_stacks[slot->id];
        stack_bytes = DEFAULT_STACK_SIZE;
    } else if (stack_bytes < 512u) {
        arch_irq_unlock(key);
        return EINVAL;
    }

    slot->stack_base  = stack_addr;
    slot->stack_bytes = stack_bytes;
    slot->entry       = entry;
    slot->arg         = arg;
    slot->exit_value  = NULL;
    slot->priority    = priority;
#if MUTEX_PRIORITY_INHERIT
    slot->base_priority = priority;
#endif
    slot->detached    = detached ? 1u : 0u;
    slot->task_errno  = 0;
    slot->joiner      = NULL;
    slot->next        = NULL;
    slot->prev        = NULL;
    slot->stack_ptr   = arch_stack_init(stack_addr, stack_bytes,
                                        task_entry_trampoline, slot,
                                        task_exit_trampoline);
    slot->state       = TASK_READY;
    active_user_tasks++;
    ready_enqueue(slot);

    if (out_id) {
        *out_id = slot->id;
    }

    if (current_task && slot->priority < current_task->priority) {
        sched_reschedule_locked();
    }
    arch_irq_unlock(key);
    return 0;
}

_Noreturn void sched_task_exit(void *exit_value)
{
    uint32_t key = arch_irq_lock();
    task_t *self = current_task;
    self->exit_value = exit_value;
    active_user_tasks--;

    if (self->detached) {
        self->state = TASK_UNUSED;
    } else {
        self->state = TASK_DEAD;
        wake_joiner(self);
    }

    sched_reschedule_locked();
    arch_irq_unlock(key);
    for (;;) {
        arch_idle_sleep(100u);
    }
}

int sched_task_join(uint16_t id, void **out_value)
{
    if (id == 0 || id >= MAX_TASKS) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    task_t *target = &tasks[id];
    if (target == current_task || target->state == TASK_UNUSED || target->detached) {
        arch_irq_unlock(key);
        return EINVAL;
    }

    if (target->state != TASK_DEAD) {
        if (target->joiner) {
            arch_irq_unlock(key);
            return EINVAL;
        }
        target->joiner = current_task;
        current_task->state = TASK_BLOCKED;
        sched_reschedule_locked();
    }

    if (out_value) {
        *out_value = target->exit_value;
    }
    target->state = TASK_UNUSED;
    arch_irq_unlock(key);
    return 0;
}

int sched_task_detach(uint16_t id)
{
    if (id == 0 || id >= MAX_TASKS) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    task_t *target = &tasks[id];
    if (target->state == TASK_UNUSED) {
        arch_irq_unlock(key);
        return EINVAL;
    }

    if (target->state == TASK_DEAD) {
        target->state = TASK_UNUSED;
    } else {
        target->detached = 1u;
    }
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
    current_task->state = TASK_SLEEPING;
    sleep_insert(current_task, tick_count + ticks);
    sched_reschedule_locked();
    arch_irq_unlock(key);
}

task_t *sched_current(void)
{
    return current_task;
}

void sched_wait_enqueue(task_t **head, task_t **tail, uint32_t irq_key)
{
    task_t *self = current_task;
    self->next = NULL;
    self->prev = *tail;
    if (*tail) {
        (*tail)->next = self;
    } else {
        *head = self;
    }
    *tail = self;
    self->state = TASK_BLOCKED;

    sched_reschedule_locked();
    arch_irq_unlock(irq_key);
}

int sched_wait_wake_one(task_t **head, task_t **tail)
{
    task_t *task = *head;
    if (!task) {
        return 0;
    }

    *head = task->next;
    if (*head) {
        (*head)->prev = NULL;
    } else {
        *tail = NULL;
    }
    task->next = NULL;
    task->prev = NULL;
    task->state = TASK_READY;
    ready_enqueue(task);

    if (current_task && task->priority < current_task->priority) {
        sched_reschedule_locked();
    }
    return 1;
}

int sched_wait_wake_all(task_t **head, task_t **tail)
{
    int woken = 0;
    int preempt = 0;
    while (*head) {
        task_t *task = *head;
        *head = task->next;
        task->next = NULL;
        task->prev = NULL;
        task->state = TASK_READY;
        ready_enqueue(task);
        if (current_task && task->priority < current_task->priority) {
            preempt = 1;
        }
        woken++;
    }
    *tail = NULL;
    if (preempt) {
        sched_reschedule_locked();
    }
    return woken;
}

void sched_set_priority(task_t *task, uint8_t priority)
{
    if (!task || task->priority == priority || priority >= IDLE_PRIORITY) {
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
    tick_count++;
    sleep_wake_due(tick_count);
    if (current_task && ready_mask != 0) {
        uint32_t highest = arch_count_trailing_zeros32(ready_mask);
        if (highest < current_task->priority
#if SCHED_ROUND_ROBIN
            || highest == current_task->priority
#endif
        ) {
            sched_reschedule_locked();
        }
    }
}

uint32_t *arch_prepare_next_task(uint32_t *current_sp)
{
    if (current_task) {
        current_task->stack_ptr = current_sp;
    }
    if (pending_next_task) {
        current_task = pending_next_task;
        pending_next_task = NULL;
    }
    return current_task ? current_task->stack_ptr : current_sp;
}

int *errno_location(void)
{
    return current_task ? &current_task->task_errno : &boot_errno;
}
