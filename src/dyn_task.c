/**
 * @file kernel/src/dyn_task.c
 * @brief Optional dynamic task TCB and default-stack pool (`ENABLE_DYN_TASK`).
 */

#include "sched_internal.h"
#include <kernel/internal/arch.h>

#if ENABLE_DYN_TASK

/** @brief Sentinel dynamic pool index indicating allocation failure (`dyn_tcbs[]` is 0-indexed). */
#define DYN_IDX_NONE 0xFFu

_Static_assert(MAX_DYNAMIC_TASKS >= 1 && MAX_DYNAMIC_TASKS <= 31,
               "MAX_DYNAMIC_TASKS must be in [1, 31] to fit the 32-task system limit");

/** @brief Valid index bitmask covering `0..MAX_DYNAMIC_TASKS-1`. */
#define DYN_ALL_MASK ((uint32_t)((1ULL << MAX_DYNAMIC_TASKS) - 1ULL))

/** @brief Pool of dynamically allocated TCBs placed contiguously in `.bss.tcbs.2`. */
static task_t dyn_tcbs[MAX_DYNAMIC_TASKS]
    __attribute__((section(".bss.tcbs.2"), used, aligned(_Alignof(task_t))));

/** @brief Aligned default stacks (`DEFAULT_STACK_SIZE` bytes each) for `dyn_tcbs[]`. */
static uint8_t default_stacks[MAX_DYNAMIC_TASKS][DEFAULT_STACK_SIZE]
    __attribute__((aligned(TASK_STACK_ALIGN)));

/** @brief Zero-initialized bitmask of allocated `dyn_tcbs[]` entries (`1` = used, `0` = free). */
static uint32_t dyn_used_mask;

/**
 * @brief Allocates a free dynamic TCB index from `dyn_tcbs[]`.
 */
static uint8_t alloc_dyn_idx(void)
{
    uint32_t avail = (~dyn_used_mask) & DYN_ALL_MASK;
    if (avail == 0u) {
        return DYN_IDX_NONE;
    }
    uint8_t idx = (uint8_t)arch_count_trailing_zeros32(avail);
    dyn_used_mask |= (1u << idx);
    return idx;
}

void sched_dyn_reset(void)
{
    dyn_used_mask = 0u;
}

void sched_dyn_free(task_t *t)
{
    KERNEL_ASSERT(t >= dyn_tcbs && t < dyn_tcbs + MAX_DYNAMIC_TASKS);
    uint32_t idx = (uint32_t)(t - dyn_tcbs);
    dyn_used_mask &= ~(1u << idx);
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

    task_t *tcb     = &dyn_tcbs[dyn_idx];
    uint8_t slot_id = (uint8_t)(tcb - __start_tcbs);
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
