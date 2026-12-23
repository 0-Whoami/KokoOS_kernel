/**
 * @file kernel/include/kernel/config.h
 * @brief Single-source compile-time kernel configuration and derived architectural constants.
 */

#ifndef KERNEL_CONFIG_H
#define KERNEL_CONFIG_H

#include <config.h>

/* --- Derived compile-time configuration flags --- */

/** @brief Enables Linux host test-port simulation (`1` = host, `0` = embedded target). */
#define TARGET_HOST (!TARGET_ARMV7EM && !TARGET_ARMV6M)

/** @brief Enables (`1`) priority inheritance on mutexes (`0` disables). */
#ifndef ENABLE_PI
#define ENABLE_PI 0
#endif

/** @brief Enables (`1`) round-robin time-slicing among equal-priority peers (`0` disables). */
#ifndef ENABLE_RR
#define ENABLE_RR 0
#endif

/** @brief Enables (`1`) tickless deadline queue, timers, and sleep APIs (`0` disables). */
#ifndef ENABLE_TIMERS
#define ENABLE_TIMERS 1
#endif

/** @brief Enables (`1`) condition variables (`cond_*`) when `ENABLE_SYNC == 1`. */
#ifndef ENABLE_CONDVAR
#define ENABLE_CONDVAR ENABLE_SYNC
#endif

/** @brief Enables (`1`) kernel blocking 32-bit event flag groups (`event_t`). */
#ifndef ENABLE_EVENT
#define ENABLE_EVENT 1
#endif

/** @brief Enables (`1`) `task_exit()` and exit trampoline setup in `arch_stack_init()`. */
#ifndef ENABLE_TASK_EXIT
#if ENABLE_TASK_JOIN || ENABLE_DYN_TASK || (defined(ENABLE_APP_SPAWN) && ENABLE_APP_SPAWN)
#define ENABLE_TASK_EXIT 1
#else
#define ENABLE_TASK_EXIT 0
#endif
#endif

/** @brief Enables (`1`) unique-priority static-rank scheduler profile (`Profile S`). */
#ifndef UNIQUE_PRIORITIES
#define UNIQUE_PRIORITIES 0
#endif

/** @brief Enables (`1`) optional idle enter/exit hooks (`sched_set_idle_hooks`). */
#ifndef ENABLE_HOOKS
#define ENABLE_HOOKS 0
#endif

/** @brief Enables (`1`) SMP memory ordering barriers (`0` = single-core signal fences only). */
#ifndef ARCH_SMP
#define ARCH_SMP 0
#endif

/* --- Separate architecture and board alignment constants (never conflated) --- */
#if TARGET_HOST
/** @brief Target C ABI stack pointer alignment in bytes. */
#define ABI_STACK_ALIGN 16u
/** @brief Architecture exception/fiber context frame alignment in bytes. */
#define ARCH_EXC_STACK_ALIGN 16u
#else
/** @brief AAPCS required stack pointer alignment in bytes. */
#define ABI_STACK_ALIGN 8u
/** @brief Cortex-M hardware exception frame alignment in bytes. */
#define ARCH_EXC_STACK_ALIGN 8u
#endif

/** @brief ARMv7E-M MPU minimum region base/size granularity in bytes. */
#define MPU_REGION_ALIGN 32u

#if HAS_MPU
/** @brief Effective task stack buffer alignment required for target + MPU guard. */
#define TASK_STACK_ALIGN 32u
#elif TARGET_HOST
/** @brief Effective task stack buffer alignment required for target ABI/exception frame. */
#define TASK_STACK_ALIGN 16u
#else
/** @brief Effective task stack buffer alignment required for target ABI/exception frame. */
#define TASK_STACK_ALIGN 8u
#endif

/** @brief Enables (`1`) redundant defensive pointer/bounds/alignment checks on hot paths. */
#ifndef ENABLE_RUNTIME_CHECKS
#define ENABLE_RUNTIME_CHECKS BUILD_DEBUG
#endif

/** @brief Marks listed 1-based pointer parameters as non-null when runtime checks are disabled. */
#if !ENABLE_RUNTIME_CHECKS && (defined(__GNUC__) || defined(__clang__))
#define KERNEL_NONNULL(...) __attribute__((nonnull(__VA_ARGS__)))
#else
#define KERNEL_NONNULL(...)
#endif

#include <kernel/config_check.h>

#endif /* KERNEL_CONFIG_H */
