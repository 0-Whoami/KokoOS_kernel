/**
 * @file kernel/include/kernel_config.h
 * @brief Compile-time kernel and architecture configuration defaults and static invariants.
 */

#ifndef KERNEL_CONFIG_H
#define KERNEL_CONFIG_H

#if defined(__has_include)
#if __has_include("config.h")
#include "config.h"
#endif
#endif

#ifndef TARGET_HOST
/** @brief Enables Linux host test-port simulation (`1` = host, `0` = embedded target). */
#define TARGET_HOST 0
#endif

#ifndef TARGET_ARMV7EM
/** @brief Enables ARMv7E-M (Cortex-M4/M7) architecture backend (`1` = enabled, `0` = disabled). */
#define TARGET_ARMV7EM 0
#endif

#ifndef BUILD_DEBUG
/** @brief Enables (`1`) debug-only internal kernel invariant assertions (`0` = release). */
#define BUILD_DEBUG 1
#endif

#ifndef COUNTER_HZ
#if TARGET_HOST
/** @brief Monotonic hardware/test counter frequency in Hz (`1000000` on host = 1 us/tick). */
#define COUNTER_HZ 1000000ULL
#else
/** @brief Monotonic hardware counter frequency in Hz (`25000000` on MPS2-AN386). */
#define COUNTER_HZ 25000000ULL
#endif
#endif

#ifndef ENABLE_PERIODIC_TICK
/** @brief Opt-in legacy periodic tick mode (`0` = tickless one-shot deadline default, `1` = periodic). */
#define ENABLE_PERIODIC_TICK 0
#endif

#ifndef TICK_HZ
/** @brief Periodic tick rate in Hz when `ENABLE_PERIODIC_TICK == 1` (`1..1000000`). */
#define TICK_HZ 1000u
#endif

#ifndef MAX_TASKS
/** @brief Total task slot capacity including idle slot 0. Valid range: `[2, 254]`. */
#define MAX_TASKS 16
#endif

#ifndef ENABLE_DYN_TASK
/** @brief Enables (`1`) pooled dynamic task creation via `task_create()` (`0` = static-only). */
#define ENABLE_DYN_TASK 0
#endif

#ifndef MAX_DYNAMIC_TASKS
#if ENABLE_DYN_TASK
/** @brief Pooled dynamic TCB/stack capacity for `task_create()`. Valid range: `[1, MAX_TASKS - 1]`. */
#define MAX_DYNAMIC_TASKS 4
#else
/** @brief Dynamic task pool disabled (`0` bytes `.bss`). */
#define MAX_DYNAMIC_TASKS 0
#endif
#endif

#ifndef MAX_PRIORITIES
/** @brief Number of priority levels (`0` = highest, `MAX_PRIORITIES - 1` = idle). Range: `[2, 32]`. */
#define MAX_PRIORITIES 32
#endif

#ifndef DEFAULT_STACK_SIZE
#if TARGET_HOST
/** @brief Default stack size in bytes (`65536` on host for `ucontext_t`, `2048` on embedded). */
#define DEFAULT_STACK_SIZE 65536u
#else
/** @brief Default stack size in bytes for dynamic tasks (`>= 512`). */
#define DEFAULT_STACK_SIZE 2048u
#endif
#endif

#ifndef IDLE_STACK_SIZE
#if TARGET_HOST
/** @brief Idle task stack size in bytes (`8192` on host, `512` on embedded). */
#define IDLE_STACK_SIZE 8192u
#else
/** @brief Idle task stack size in bytes (`512` on embedded). */
#define IDLE_STACK_SIZE 512u
#endif
#endif

#ifndef SCHED_ROUND_ROBIN
/** @brief Enables (`1`) or disables (`0`) equal-priority time-slice rotation when peers are ready. */
#define SCHED_ROUND_ROBIN 1
#endif

#ifndef SCHED_RR_SLICE_US
/** @brief Equal-priority round-robin time slice in microseconds when `SCHED_ROUND_ROBIN == 1`. */
#define SCHED_RR_SLICE_US 1000u
#endif

#ifndef ENABLE_SYNC
/** @brief Enables (`1`) kernel synchronization module (`mutex_*` / `cond_*`). */
#define ENABLE_SYNC 0
#endif

#ifndef MUTEX_PRIORITY_INHERIT
#if ENABLE_SYNC
/** @brief Enables (`1`) nested priority inheritance across held mutexes (`0` disables). */
#define MUTEX_PRIORITY_INHERIT 1
#else
#define MUTEX_PRIORITY_INHERIT 0
#endif
#endif

#ifndef ENABLE_CONDVAR
#if ENABLE_SYNC
/** @brief Enables (`1`) condition variables (`cond_*`) when `ENABLE_SYNC == 1`. */
#define ENABLE_CONDVAR 1
#else
#define ENABLE_CONDVAR 0
#endif
#endif

#ifndef ENABLE_TASK_JOIN
/** @brief Enables (`1`) `task_join()` / `task_detach()` and `TASK_DEAD` exit-value retention. */
#define ENABLE_TASK_JOIN 0
#endif

#ifndef ENABLE_TASK_ERRNO
/** @brief Enables (`1`) per-task `task_errno` storage in `task_t`. */
#define ENABLE_TASK_ERRNO 0
#endif

#ifndef ENABLE_STACK_GUARD
/** @brief Enables (`1`) stack-base guard canary initialization and overflow detection. */
#define ENABLE_STACK_GUARD 0
#endif

#ifndef HAS_FPU
/** @brief Enables (`1`) hardware FPU register save/restore on ARMv7E-M context switches. */
#define HAS_FPU 0
#endif

#ifndef HAS_MPU
/** @brief Enables (`1`) ARMv7E-M hardware MPU 32-byte No-Access stack guard region. */
#define HAS_MPU 0
#endif

#ifndef HAS_DMA
/** @brief Dispatches `accel_copy()` to `arch_accel_copy()` when `1`. */
#define HAS_DMA 0
#endif

#ifndef HAS_DSP
/** @brief Dispatches `accel_dot_i16()` to ARMv7E-M `smlad` when `1`. */
#define HAS_DSP 0
#endif

#ifndef HAS_CRC
/** @brief Dispatches `accel_crc32()` to `arch_accel_crc32()` when `1`. */
#define HAS_CRC 0
#endif

#ifndef CRC32_FAST
/** @brief Software CRC-32 LUT tier (`0` = bitwise, `1` = 64B nibble, `2` = 1KiB byte). */
#define CRC32_FAST 0
#endif

#ifndef KERNEL_IRQ_PRIO
#ifdef __ASSEMBLER__
#define KERNEL_IRQ_PRIO 0x80
#else
/** @brief ARMv7E-M `BASEPRI` threshold masked by `arch_irq_lock()` (`0x10..0xE0`, 4-bit aligned). */
#define KERNEL_IRQ_PRIO 0x80u
#endif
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

#ifndef TASK_STACK_ALIGN
#if HAS_MPU
/** @brief Effective task stack buffer alignment required for target + MPU guard. */
#define TASK_STACK_ALIGN MPU_REGION_ALIGN
#else
/** @brief Effective task stack buffer alignment required for target ABI/exception frame. */
#define TASK_STACK_ALIGN ABI_STACK_ALIGN
#endif
#endif

#ifndef __ASSEMBLER__
_Static_assert(TARGET_HOST == 0 || TARGET_HOST == 1, "TARGET_HOST must be 0 or 1");
_Static_assert(TARGET_ARMV7EM == 0 || TARGET_ARMV7EM == 1, "TARGET_ARMV7EM must be 0 or 1");
_Static_assert((TARGET_HOST + TARGET_ARMV7EM) == 1,
               "Exactly one target architecture (TARGET_HOST or TARGET_ARMV7EM) must be selected");
_Static_assert(!(HAS_MPU && TARGET_HOST), "HAS_MPU is not supported on TARGET_HOST");
_Static_assert(COUNTER_HZ >= 1000ULL, "COUNTER_HZ must be >= 1000 Hz");
_Static_assert(!ENABLE_PERIODIC_TICK || (TICK_HZ >= 1u && TICK_HZ <= COUNTER_HZ),
               "TICK_HZ must be in [1, COUNTER_HZ] when ENABLE_PERIODIC_TICK=1");
_Static_assert(MAX_PRIORITIES >= 2 && MAX_PRIORITIES <= 32,
               "MAX_PRIORITIES must be in [2, 32] for 32-bit bitmap");
_Static_assert(MAX_TASKS >= 2 && MAX_TASKS <= 255,
               "MAX_TASKS must be in [2, 255] (slot 0 is idle / TASK_NONE sentinel)");
_Static_assert(MAX_DYNAMIC_TASKS >= 0 && MAX_DYNAMIC_TASKS < MAX_TASKS,
               "MAX_DYNAMIC_TASKS must be in [0, MAX_TASKS - 1]");
_Static_assert(!ENABLE_DYN_TASK || MAX_DYNAMIC_TASKS >= 1,
               "ENABLE_DYN_TASK=1 requires MAX_DYNAMIC_TASKS >= 1");
_Static_assert(DEFAULT_STACK_SIZE >= 512u, "DEFAULT_STACK_SIZE must be >= 512 bytes");
_Static_assert((DEFAULT_STACK_SIZE % TASK_STACK_ALIGN) == 0u,
               "DEFAULT_STACK_SIZE must be a multiple of TASK_STACK_ALIGN");
_Static_assert(IDLE_STACK_SIZE >= 256u, "IDLE_STACK_SIZE must be >= 256 bytes");
_Static_assert((IDLE_STACK_SIZE % TASK_STACK_ALIGN) == 0u,
               "IDLE_STACK_SIZE must be a multiple of TASK_STACK_ALIGN");
_Static_assert(!SCHED_ROUND_ROBIN || SCHED_RR_SLICE_US >= 1u,
               "SCHED_RR_SLICE_US must be >= 1 when SCHED_ROUND_ROBIN=1");
_Static_assert(KERNEL_IRQ_PRIO >= 0x10u && KERNEL_IRQ_PRIO <= 0xE0u &&
                   (KERNEL_IRQ_PRIO & 0x0Fu) == 0u,
               "KERNEL_IRQ_PRIO must be in [0x10, 0xE0] and 4-bit aligned");
_Static_assert((TASK_STACK_ALIGN & (TASK_STACK_ALIGN - 1u)) == 0u &&
                   TASK_STACK_ALIGN >= ABI_STACK_ALIGN &&
                   TASK_STACK_ALIGN >= ARCH_EXC_STACK_ALIGN,
               "TASK_STACK_ALIGN must be power-of-2 and >= ABI/exception alignment");
#endif /* __ASSEMBLER__ */

#endif /* KERNEL_CONFIG_H */
