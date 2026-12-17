/**
 * @file kernel/include/kernel/internal/debug.h
 * @brief Debug-only internal invariant assertions (zero-cost in release builds).
 */

#ifndef KERNEL_DEBUG_H
#define KERNEL_DEBUG_H

#include <kernel/config.h>

#if BUILD_DEBUG
/**
 * @brief Traps when an internal kernel invariant @p cond fails in debug builds.
 *
 * @param cond Boolean invariant expression (must have no side effects).
 */
#define KERNEL_ASSERT(cond) \
    do {                    \
        if (!(cond)) {      \
            __builtin_trap(); \
        }                   \
    } while (0)
#else
/** @brief Compiled-out invariant check in release builds (`BUILD_DEBUG == 0`). */
#define KERNEL_ASSERT(cond) ((void)0)
#endif

#endif /* KERNEL_DEBUG_H */
