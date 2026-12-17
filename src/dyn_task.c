/**
 * @file kernel/modules/dyn_task.c
 * @brief Optional dynamic task TCB and default-stack pool (`ENABLE_DYN_TASK`).
 */

#include "sched_internal.h"
#include <kernel/internal/arch.h>

#if ENABLE_DYN_TASK

/** @brief Sentinel dynamic pool index indicating allocation failure (`dyn_tasks[]` is 0-indexed). */
#define DYN_IDX_NONE 0xFFu

_Static_assert(MAX_DYNAMIC_TASKS <= 254,
               "MAX_DYNAMIC_TASKS must fit below DYN_IDX_NONE (0xFF)");

/** @brief Pool of dynamically allocated TCBs (`TASK_UNUSED` when free). */
static task_t dyn_tasks[MAX_DYNAMIC_TASKS];

/** @brief Aligned default stacks (`DEFAULT_STACK_SIZE` bytes each) for `dyn_tasks[]`. */
static uint8_t default_stacks[MAX_DYNAMIC_TASKS][DEFAULT_STACK_SIZE]
    __attribute__((aligned(TASK_STACK_ALIGN)));

#if MAX_DYNAMIC_TASKS <= 32
/** @brief Bitmask of free entries in `dyn_tasks[]` (`1` = free). */
static uint32_t free_dyn_mask;
#endif

/**
 * @brief Allocates a free dynamic TCB index from `dyn_tasks[]`.
 */
static uint8_t alloc_dyn_idx(void)
{
#if MAX_DYNAMIC_TASKS <= 32
    if (free_dyn_mask == 0u) {
        return DYN_IDX_NONE;
    }
    uint8_t idx = (uint8_t)arch_count_trailing_zeros32(free_dyn_mask);
    free_dyn_mask &= ~(1u << idx);
    return idx;
#else
    for (uint8_t i = 0u; i < MAX_DYNAMIC_TASKS; i++) {
        if (dyn_tasks[i].state == TASK_UNUSED) {
            return i;
        }
    }
    return DYN_IDX_NONE;
#endif
}

void sched_dyn_init(void)
{
#if MAX_DYNAMIC_TASKS <= 32
    free_dyn_mask = 0xFFFFFFFFu >> (32u - MAX_DYNAMIC_TASKS);
#endif
    for (uint16_t i = 0u; i < MAX_DYNAMIC_TASKS; i++) {
        dyn_tasks[i].state = TASK_UNUSED;
    }
}

void sched_dyn_free(task_t *t)
{
    KERNEL_ASSERT(t >= dyn_tasks && t < dyn_tasks + MAX_DYNAMIC_TASKS);
#if MAX_DYNAMIC_TASKS <= 32
    uint32_t idx = (uint32_t)(t - dyn_tasks);
    free_dyn_mask |= (1u << idx);
#else
    (void)t;
#endif
}

int task_create(task_id_t *out_id, void *stack_addr, size_t stack_bytes,
                uint8_t priority, uint8_t detached,
                void *(*entry)(void *), void *arg)
{
    if (!entry || priority >= IDLE_PRIORITY) {
        return -EINVAL;
    }
    if (stack_addr && (stack_bytes < 512u ||
                       (((uintptr_t)stack_addr & (TASK_STACK_ALIGN - 1u)) != 0u))) {
        return -EINVAL;
    }

    uint32_t key     = arch_irq_lock();
    uint8_t  dyn_idx = alloc_dyn_idx();
    if (dyn_idx == DYN_IDX_NONE) {
        arch_irq_unlock(key);
        return -EAGAIN;
    }

    uint8_t slot_id = sched_alloc_slot();
    if (slot_id == TASK_NONE) {
#if MAX_DYNAMIC_TASKS <= 32
        free_dyn_mask |= (1u << dyn_idx);
#endif
        arch_irq_unlock(key);
        return -EAGAIN;
    }

    task_t *tcb = &dyn_tasks[dyn_idx];
    if (!stack_addr) {
        stack_addr  = default_stacks[dyn_idx];
        stack_bytes = DEFAULT_STACK_SIZE;
    }

    uint8_t flags = detached ? TASK_FLAG_DETACHED : 0u;
    sched_task_init_and_schedule(tcb, slot_id, stack_addr, stack_bytes, priority,
                                 flags, entry, arg, out_id);
    arch_irq_unlock(key);
    return EOK;
}

#endif /* ENABLE_DYN_TASK */
