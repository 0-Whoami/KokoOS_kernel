/**
 * @file kernel/src/event.c
 * @brief Kernel-native blocking 32-bit event flag group implementation.
 */

#include <kernel/arch.h>
#include <kernel/event.h>
#include <kernel/sched.h>

#if ENABLE_EVENT

void event_set(event_t *ev, uint32_t mask)
{
#if ENABLE_RUNTIME_CHECKS
    if (!ev) {
        return;
    }
#endif
    if (mask == 0u) {
        return;
    }
    uint32_t key = arch_irq_lock();
    ev->bits |= mask;
    (void)sched_wait_wake_all(&ev->wq);
    arch_irq_unlock(key);
}

void event_clear(event_t *ev, uint32_t mask)
{
#if ENABLE_RUNTIME_CHECKS
    if (!ev) {
        return;
    }
#endif
    if (mask == 0u) {
        return;
    }
    uint32_t key = arch_irq_lock();
    ev->bits &= ~mask;
    arch_irq_unlock(key);
}

uint32_t event_wait_any(event_t *ev, uint32_t mask)
{
#if ENABLE_RUNTIME_CHECKS
    if (!ev) {
        return 0u;
    }
#endif
    if (mask == 0u) {
        return 0u;
    }
    uint32_t key = arch_irq_lock();
    while ((ev->bits & mask) == 0u) {
        sched_wait_enqueue(&ev->wq, key);
        key = arch_irq_lock();
    }
    uint32_t matched = ev->bits & mask;
    ev->bits &= ~matched;
    arch_irq_unlock(key);
    return matched;
}

uint32_t event_wait_all(event_t *ev, uint32_t mask)
{
#if ENABLE_RUNTIME_CHECKS
    if (!ev) {
        return 0u;
    }
#endif
    if (mask == 0u) {
        return 0u;
    }
    uint32_t key = arch_irq_lock();
    while ((ev->bits & mask) != mask) {
        sched_wait_enqueue(&ev->wq, key);
        key = arch_irq_lock();
    }
    ev->bits &= ~mask;
    arch_irq_unlock(key);
    return mask;
}

#endif /* ENABLE_EVENT */
