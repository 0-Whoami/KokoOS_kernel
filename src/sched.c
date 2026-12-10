#include "sched.h"
#include "arch.h"
#include "errno.h"

#define IDLE_PRIORITY      ((uint8_t)(MAX_PRIORITIES - 1))
#define TASK_FLAG_DETACHED 0x01u
#define TASK_FLAG_STATIC   0x02u

static task_t  *task_slots[MAX_TASKS];
static task_t   idle_task;
static uint8_t  idle_stack[IDLE_STACK_SIZE] __attribute__((aligned(16)));

#if MAX_DYNAMIC_TASKS > 0
static task_t   dyn_tasks[MAX_DYNAMIC_TASKS];
static uint8_t  default_stacks[MAX_DYNAMIC_TASKS][DEFAULT_STACK_SIZE]
                __attribute__((aligned(16)));
#endif

static uint32_t ready_mask;
static uint8_t  ready_head[MAX_PRIORITIES];
static uint8_t  ready_tail[MAX_PRIORITIES];
static uint8_t  sleep_head;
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
    uint8_t id = task->id;
    uint8_t tail = ready_tail[prio];
    task->next = TASK_NONE;
    task->prev = tail;
    if (tail != TASK_NONE) {
        task_slots[tail]->next = id;
    } else {
        ready_head[prio] = id;
    }
    ready_tail[prio] = id;
    ready_mask |= (1u << prio);
}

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
    return task_slots[ready_head[prio]];
}

#if ENABLE_TASK_JOIN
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
        if (active_user_tasks == 0 && sleep_head == TASK_NONE) {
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
        if (sleep_head != TASK_NONE) {
            int32_t diff = (int32_t)(task_slots[sleep_head]->wake_tick - tick_count);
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

static uint8_t alloc_task_slot(void)
{
    for (uint8_t i = 1; i < MAX_TASKS; i++) {
        if (task_slots[i] == NULL) {
            return i;
        }
    }
    return TASK_NONE;
}

static void task_init_and_schedule(task_t *tcb, uint8_t slot_id,
                                   void *stack_addr, size_t stack_bytes,
                                   uint8_t priority, uint8_t flags,
                                   void *(*entry)(void *), void *arg,
                                   uint16_t *out_id)
{
    task_slots[slot_id] = tcb;
    tcb->id             = slot_id;
    tcb->entry          = entry;
    tcb->arg            = arg;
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
    tcb->stack_ptr      = arch_stack_init(stack_addr, stack_bytes,
                                          task_entry_trampoline, tcb,
                                          task_exit_trampoline);
    tcb->state          = TASK_READY;
    active_user_tasks++;
    ready_enqueue(tcb);

    if (out_id) {
        *out_id = slot_id;
    }

    if (current_task && tcb->priority < current_task->priority) {
        sched_reschedule_locked();
    }
}

void sched_init(void)
{
    arch_init();
    ready_mask = 0;
    sleep_head = TASK_NONE;
    current_task = NULL;
    pending_next_task = NULL;
    tick_count = 0;
    active_user_tasks = 0;
    boot_errno = 0;

    for (uint16_t i = 0; i < MAX_PRIORITIES; i++) {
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

    /* Slot 0 is permanently reserved for the idle task. */
    task_t *idle = &idle_task;
    task_slots[0]       = idle;
    idle->id            = 0;
    idle->priority      = IDLE_PRIORITY;
#if MUTEX_PRIORITY_INHERIT
    idle->base_priority = IDLE_PRIORITY;
#endif
    idle->flags         = TASK_FLAG_DETACHED | TASK_FLAG_STATIC;
    idle->entry         = idle_entry;
    idle->arg           = NULL;
    idle->wake_tick     = 0;
#if ENABLE_TASK_ERRNO
    idle->task_errno    = 0;
#endif
    idle->next          = TASK_NONE;
    idle->prev          = TASK_NONE;
#if ENABLE_TASK_JOIN
    idle->joiner        = TASK_NONE;
#endif
    idle->stack_ptr     = arch_stack_init(idle_stack, IDLE_STACK_SIZE,
                                          task_entry_trampoline, idle,
                                          task_exit_trampoline);
    idle->state         = TASK_READY;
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

int sched_task_create_static(task_t *tcb, void *stack_addr, size_t stack_bytes,
                             uint8_t priority, uint8_t detached,
                             void *(*entry)(void *), void *arg, uint16_t *out_id)
{
    if (!tcb || !stack_addr || stack_bytes < 512u || !entry || priority >= IDLE_PRIORITY) {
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
    if (stack_addr && stack_bytes < 512u) {
        return EINVAL;
    }

    uint32_t key = arch_irq_lock();
    task_t *tcb = NULL;
    uint8_t dyn_idx = 0;
    for (uint8_t i = 0; i < MAX_DYNAMIC_TASKS; i++) {
        if (dyn_tasks[i].state == TASK_UNUSED) {
            tcb = &dyn_tasks[i];
            dyn_idx = i;
            break;
        }
    }

    uint8_t slot_id = tcb ? alloc_task_slot() : TASK_NONE;
    if (!tcb || slot_id == TASK_NONE) {
        arch_irq_unlock(key);
        return EAGAIN;
    }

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
    task_t *self = current_task;
    active_user_tasks--;

#if ENABLE_TASK_JOIN
    if (self->flags & TASK_FLAG_DETACHED) {
        task_slots[self->id] = NULL;
        self->state = TASK_UNUSED;
    } else {
        self->exit_value = exit_value;
        self->state = TASK_DEAD;
        wake_joiner(self);
    }
#else
    (void)exit_value;
    task_slots[self->id] = NULL;
    self->state = TASK_UNUSED;
#endif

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
    if (!target || target == current_task || target->state == TASK_UNUSED ||
        (target->flags & TASK_FLAG_DETACHED)) {
        arch_irq_unlock(key);
        return EINVAL;
    }

    if (target->state != TASK_DEAD) {
        if (target->joiner != TASK_NONE) {
            arch_irq_unlock(key);
            return EINVAL;
        }
        target->joiner = current_task->id;
        current_task->state = TASK_BLOCKED;
        sched_reschedule_locked();
    }

    if (out_value) {
        *out_value = target->exit_value;
    }
    task_slots[id] = NULL;
    target->state = TASK_UNUSED;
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
    if (target->state == TASK_DEAD) {
        task_slots[id] = NULL;
        target->state = TASK_UNUSED;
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
    current_task->state = TASK_SLEEPING;
    sleep_insert(current_task, tick_count + ticks);
    sched_reschedule_locked();
    arch_irq_unlock(key);
}

task_t *sched_current(void)
{
    return current_task;
}

task_t *sched_task(uint8_t id)
{
    return (id < MAX_TASKS) ? task_slots[id] : NULL;
}

void sched_wait_enqueue(uint8_t *head, uint8_t *tail, uint32_t irq_key)
{
    task_t *self = current_task;
    uint8_t id = self->id;
    self->next = TASK_NONE;
    self->prev = *tail;
    if (*tail != TASK_NONE) {
        task_slots[*tail]->next = id;
    } else {
        *head = id;
    }
    *tail = id;
    self->state = TASK_BLOCKED;

    sched_reschedule_locked();
    arch_irq_unlock(irq_key);
}

int sched_wait_wake_one(uint8_t *head, uint8_t *tail)
{
    if (*head == TASK_NONE) {
        return 0;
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

    if (current_task && task->priority < current_task->priority) {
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
        if (current_task && task->priority < current_task->priority) {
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
#if ENABLE_TASK_ERRNO
    return current_task ? &current_task->task_errno : &boot_errno;
#else
    return &boot_errno;
#endif
}
