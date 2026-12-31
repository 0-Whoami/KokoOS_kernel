/**
 * @file kernel/include/kernel/event.h
 * @brief Kernel-native blocking 32-bit event flag group backed by @ref waitq_t.
 */

#ifndef KERNEL_EVENT_H
#define KERNEL_EVENT_H

#include <kernel/config.h>
#include <kernel/waitq.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if ENABLE_EVENT

/**
 * @brief Blocking 32-bit event flag group using a single 1-byte wait queue.
 */
typedef struct event {
    uint32_t bits; /**< Current bitmask of posted event flags. */
    waitq_t  wq;   /**< Circular FIFO queue of tasks blocked waiting on flags. */
} event_t;

#ifdef __cplusplus
static_assert(sizeof(event_t) == 8u, "event_t must be 8 bytes");
/** @brief Zero-initializer for a static or stack-allocated @ref event_t. */
#define EVENT_INIT {}
#else
KERNEL_STATIC_ASSERT(sizeof(event_t) == 8u, "event_t must be 8 bytes");
/** @brief Zero-initializer for a static or stack-allocated @ref event_t. */
#define EVENT_INIT { 0 }
#endif

/**
 * @brief Initializes an event group to empty bits and empty wait queue.
 *
 * @param[out] ev Event group to initialize.
 */
KERNEL_NONNULL(1)
static inline void event_init(event_t *ev)
{
#if ENABLE_RUNTIME_CHECKS
    if (!ev) {
        return;
    }
#endif
    ev->bits = 0u;
    waitq_init(&ev->wq);
}

/**
 * @brief Atomically sets `mask` bits in `ev` and wakes blocked waiters.
 *
 * Safe to call from both task context and ISR context.
 *
 * @param[in,out] ev   Target event group.
 * @param[in]     mask Bitmask of flags to set (no-op if 0 or `ev == NULL`).
 */
void event_set(event_t *ev, uint32_t mask) KERNEL_NONNULL(1);

/**
 * @brief Atomically clears `mask` bits in `ev`.
 *
 * Safe to call from both task context and ISR context.
 *
 * @param[in,out] ev   Target event group.
 * @param[in]     mask Bitmask of flags to clear (no-op if `ev == NULL`).
 */
void event_clear(event_t *ev, uint32_t mask) KERNEL_NONNULL(1);

/**
 * @brief Reads the current event bitmask with acquire semantics.
 *
 * @param[in] ev Target event group.
 * @return Current flag bits (0 if `ev == NULL`).
 */
KERNEL_NONNULL(1)
static inline uint32_t event_get(const event_t *ev)
{
#if ENABLE_RUNTIME_CHECKS
    if (!ev) {
        return 0u;
    }
#endif
#if ARCH_SMP
    return __atomic_load_n(&ev->bits, __ATOMIC_ACQUIRE);
#else
    uint32_t bits = __atomic_load_n(&ev->bits, __ATOMIC_RELAXED);
    __atomic_signal_fence(__ATOMIC_ACQUIRE);
    return bits;
#endif
}

/**
 * @brief Blocks the current task until any bit in `mask` is set, then clears and returns matched bits.
 *
 * Blocks on the scheduler wait queue under a single critical section so the CPU
 * can enter sleep without livelock.
 *
 * @param[in,out] ev   Target event group.
 * @param[in]     mask Non-zero bitmask of flags to await.
 * @return Matched bitmask that woke the task (0 if `ev == NULL` or `mask == 0`).
 */
uint32_t event_wait_any(event_t *ev, uint32_t mask) KERNEL_NONNULL(1);

/**
 * @brief Blocks the current task until all bits in `mask` are set, then clears and returns `mask`.
 *
 * @param[in,out] ev   Target event group.
 * @param[in]     mask Non-zero bitmask of flags to await.
 * @return `mask` once all bits were observed set and cleared (0 if `ev == NULL` or `mask == 0`).
 */
uint32_t event_wait_all(event_t *ev, uint32_t mask) KERNEL_NONNULL(1);

#endif /* ENABLE_EVENT */

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_EVENT_H */
