/**
 * @file kernel/include/kernel/config.h
 * @brief Single-source compile-time kernel configuration and derived architectural constants.
 */

#ifndef KERNEL_CONFIG_H
#define KERNEL_CONFIG_H

#include <config.h>

/* --- Derived compile-time configuration flags (never set independently) --- */

/** @brief Enables Linux host test-port simulation (`1` = host, `0` = embedded target). */
#define TARGET_HOST (!TARGET_ARMV7EM)

/** @brief Enables (`1`) condition variables (`cond_*`) when `ENABLE_SYNC == 1`. */
#define ENABLE_CONDVAR ENABLE_SYNC

/** @brief Enables (`1`) nested priority inheritance across held mutexes (`0` disables). */
#define MUTEX_PRIORITY_INHERIT ENABLE_SYNC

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
