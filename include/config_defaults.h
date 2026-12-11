/**
 * @file kernel/include/config_defaults.h
 * @brief Compile-time configuration defaults and static invariant checks.
 */

#ifndef CONFIG_DEFAULTS_H
#define CONFIG_DEFAULTS_H

#if defined(__has_include)
#if __has_include("config.h")
#include "config.h"
#endif
#endif

#ifndef TARGET_HOST
/** @brief Enables Linux host HAL simulation paths (`1` = host, `0` = embedded target). */
#define TARGET_HOST 0
#endif

#ifndef TARGET_ARMV7EM
/** @brief Enables ARMv7E-M (Cortex-M4/M7) hardware and DSP paths (`1` = enabled, `0` = disabled). */
#define TARGET_ARMV7EM 0
#endif

#ifndef TICK_HZ
/** @brief OS system tick frequency in Hz. Invariant: `TICK_HZ >= 1` (`_Static_assert`). */
#define TICK_HZ 1000
#endif

#ifndef MAX_TASKS
/** @brief Total task slot capacity in `task_slots[]`, including idle slot `0`. Valid range: `[2, 254]` (`0xFF` is `TASK_NONE`, `_Static_assert`). */
#define MAX_TASKS 16
#endif

#ifndef MAX_DYNAMIC_TASKS
/** @brief Pooled dynamic TCB/stack capacity for sched_task_create() (`0` omits pool `.bss`). Valid range: `[0, MAX_TASKS - 1]` (`_Static_assert`). */
#define MAX_DYNAMIC_TASKS 8
#endif

#ifndef MAX_PRIORITIES
/** @brief Number of scheduler priority levels (`0` = highest, `MAX_PRIORITIES - 1` = idle). Valid range: `[2, 32]` for 32-bit `ready_mask` (`_Static_assert`). */
#define MAX_PRIORITIES 32
#endif

#ifndef MAX_FILES
/** @brief Static `fd_table[]` capacity (`0..2` bound to `tty0`; `0` enables zero-RAM stdio-only mode). Valid range: `MAX_FILES >= 0`. */
#define MAX_FILES 16
#endif

#ifndef DEFAULT_STACK_SIZE
/** @brief Default stack size in bytes for dynamic tasks and `pthread_attr_init()`. Invariant: `DEFAULT_STACK_SIZE >= 512` (`_Static_assert`). */
#define DEFAULT_STACK_SIZE 2048
#endif

#ifndef IDLE_STACK_SIZE
#if TARGET_HOST
/** @brief Idle task stack size in bytes (`8192` on host, `512` on embedded). Invariant: `IDLE_STACK_SIZE >= 256` (`_Static_assert`). */
#define IDLE_STACK_SIZE 8192
#else
/** @brief Idle task stack size in bytes (`8192` on host, `512` on embedded). Invariant: `IDLE_STACK_SIZE >= 256` (`_Static_assert`). */
#define IDLE_STACK_SIZE 512
#endif
#endif

#ifndef SCHED_ROUND_ROBIN
/** @brief Enables (`1`) or disables (`0`) round-robin rotation of equal-priority tasks on tick. */
#define SCHED_ROUND_ROBIN 1
#endif

#ifndef SCHED_RR_TICKS
/** @brief Number of OS ticks per equal-priority round-robin time slice (`1` = rotate every tick). */
#define SCHED_RR_TICKS 1
#endif

#ifndef MUTEX_PRIORITY_INHERIT
/** @brief Enables (`1`) priority inheritance on mutex contention and `base_priority` in `task_t` (`0` omits both). */
#define MUTEX_PRIORITY_INHERIT 1
#endif

#ifndef ENABLE_APP_HOOKS
/** @brief Enables (`1`) `.app_init` / `.app_exit` hook dispatch (`0` compiles hook macros to no-ops). */
#define ENABLE_APP_HOOKS 1
#endif

#ifndef ENABLE_SLEEP_HOOKS
/** @brief Enables (`1`) `sched_on_sleep_enter()` / `sched_on_sleep_exit()` calls around arch_idle_sleep() (`0` omits them). */
#define ENABLE_SLEEP_HOOKS 1
#endif

#ifndef ENABLE_EVENTS
/** @brief Enables (`1`) `.app_event` dispatch and `app_broadcast_event()` (`0` makes broadcast a no-op). */
#define ENABLE_EVENTS 1
#endif

#ifndef ENABLE_PRINTF_64
/** @brief Enables (`1`) 64-bit integer formatting and `l`/`ll` modifiers in `os_vsnprintf()` (`0` restricts to 32-bit). */
#define ENABLE_PRINTF_64 0
#endif

#ifndef PRINTF_BUF_SIZE
#if TARGET_HOST
/** @brief Stack flush buffer size in bytes for `os_printf()` (`256` on host, `64` on embedded). */
#define PRINTF_BUF_SIZE 256
#else
/** @brief Stack flush buffer size in bytes for `os_printf()` (`256` on host, `64` on embedded). */
#define PRINTF_BUF_SIZE 64
#endif
#endif

#ifndef ENABLE_TASK_JOIN
/** @brief Enables (`1`) task joining (`joiner`/`exit_value` in `task_t`); `0` reclaims slots on exit and returns `ENOSYS` from join. */
#define ENABLE_TASK_JOIN 1
#endif

#ifndef ENABLE_TASK_ERRNO
/** @brief Enables (`1`) per-task `task_errno` in `task_t`; `0` routes errno_location() to a single shared slot. */
#define ENABLE_TASK_ERRNO 1
#endif

#ifndef ENABLE_CONDVAR
/** @brief Enables (`1`) `pthread_cond_*` and condition-channel primitives (`0` omits them). */
#define ENABLE_CONDVAR 1
#endif

#ifndef HAS_FPU
/** @brief Enables (`1`) hardware FPU register save/restore (`s16-s31`, `EXC_RETURN`) in context switches (`0` omits FPU stacking). */
#define HAS_FPU 0
#endif

#ifndef HAS_DMA
/** @brief Dispatches accel_copy() to arch_accel_copy() when `1`, or `__builtin_memcpy` when `0`. */
#define HAS_DMA 0
#endif

#ifndef HAS_DSP
/** @brief Dispatches accel_dot_i16() to ARMv7E-M `smlad` when `1` (with `TARGET_ARMV7EM=1`), or scalar loop when `0`. */
#define HAS_DSP 0
#endif

#ifndef HAS_CRC
/** @brief Dispatches accel_crc32() to arch_accel_crc32() when `1`, or software CRC-32 when `0`. */
#define HAS_CRC 0
#endif

#ifndef CRC32_FAST
/** @brief Selects software accel_crc32() LUT (`0` = bit-by-bit, `1` = 64-byte nibble LUT, `2` = 1 KiB 256-entry byte LUT) when `HAS_CRC == 0`. */
#define CRC32_FAST 0
#endif

#ifndef ENABLE_FD_ACCESS_CHECK
/** @brief Stores open mode flags in `fd_table[]` and enforces `O_RDONLY`/`O_WRONLY` (`1`) or omits flags (`0`). */
#define ENABLE_FD_ACCESS_CHECK 0
#endif

#ifndef ENABLE_STACK_GUARD
/** @brief Enables (`1`) per-task stack-base canary initialization and overflow checks (`0` omits `stack_base` overhead). */
#define ENABLE_STACK_GUARD 0
#endif

#ifndef HAS_MPU
/** @brief Enables (`1`) ARMv7E-M hardware MPU 32-byte No-Access stack guard region (`0` disables MPU). */
#define HAS_MPU 0
#endif

#ifndef KERNEL_IRQ_PRIO
#ifdef __ASSEMBLER__
#define KERNEL_IRQ_PRIO 0x80
#else
/** @brief ARMv7E-M `BASEPRI` threshold masked by arch_irq_lock() (`0x10..0xE0`, 4-bit aligned). */
#define KERNEL_IRQ_PRIO 0x80u
#endif
#endif

#ifndef MAX_SPAWN_SLOTS
/** @brief Maximum concurrent pending app spawn argument slots (`0` or positive). */
#define MAX_SPAWN_SLOTS 4
#endif

#ifndef __ASSEMBLER__
_Static_assert(MAX_PRIORITIES >= 2 && MAX_PRIORITIES <= 32,
               "MAX_PRIORITIES must be in [2, 32] for 32-bit bitmap");
_Static_assert(MAX_TASKS >= 2 && MAX_TASKS <= 254,
               "MAX_TASKS must be in [2, 254] (0xFF is TASK_NONE sentinel)");
_Static_assert(MAX_DYNAMIC_TASKS >= 0 && MAX_DYNAMIC_TASKS < MAX_TASKS,
               "MAX_DYNAMIC_TASKS must be in [0, MAX_TASKS - 1]");
_Static_assert(TICK_HZ >= 1, "TICK_HZ must be positive");
_Static_assert(SCHED_RR_TICKS >= 1, "SCHED_RR_TICKS must be positive");
_Static_assert(PRINTF_BUF_SIZE >= 16, "PRINTF_BUF_SIZE must be >= 16");
_Static_assert(DEFAULT_STACK_SIZE >= 512, "Stack too small");
_Static_assert(IDLE_STACK_SIZE >= 256, "Idle stack too small");
_Static_assert(!(TARGET_HOST && TARGET_ARMV7EM),
               "TARGET_HOST and TARGET_ARMV7EM are mutually exclusive");
_Static_assert(!(TARGET_HOST && (TICK_HZ > 1000000000L)),
               "TICK_HZ must be <= 1000000000 on TARGET_HOST");
_Static_assert(!(HAS_MPU && TARGET_HOST), "HAS_MPU is not supported on TARGET_HOST");
_Static_assert(MAX_SPAWN_SLOTS >= 0, "MAX_SPAWN_SLOTS must be non-negative");
_Static_assert(KERNEL_IRQ_PRIO >= 0x10u && KERNEL_IRQ_PRIO <= 0xE0u &&
                   (KERNEL_IRQ_PRIO & 0x0Fu) == 0u,
               "KERNEL_IRQ_PRIO must be in [0x10, 0xE0] and 4-bit aligned");
#endif

#endif /* CONFIG_DEFAULTS_H */
