/**
 * @file kernel/include/kernel/config_check.h
 * @brief Compile-time `_Static_assert` validation for every KokoOS configuration key.
 */

#ifndef CONFIG_CHECK_H
#define CONFIG_CHECK_H

#ifndef __ASSEMBLER__

_Static_assert(TARGET_ARMV7EM == 0 || TARGET_ARMV7EM == 1,
               "TARGET_ARMV7EM must be 0 or 1");
_Static_assert(TARGET_ARMV6M == 0 || TARGET_ARMV6M == 1,
               "TARGET_ARMV6M must be 0 or 1");
_Static_assert(TARGET_HOST == 0 || TARGET_HOST == 1,
               "TARGET_HOST must be 0 or 1");
_Static_assert((TARGET_HOST + TARGET_ARMV7EM + TARGET_ARMV6M) == 1,
               "Exactly one target architecture must be active");
_Static_assert(BUILD_DEBUG == 0 || BUILD_DEBUG == 1,
               "BUILD_DEBUG must be 0 or 1");
_Static_assert(ENABLE_RUNTIME_CHECKS == 0 || ENABLE_RUNTIME_CHECKS == 1,
               "ENABLE_RUNTIME_CHECKS must be 0 or 1");
_Static_assert(!(HAS_MPU && TARGET_HOST),
               "HAS_MPU is not supported on TARGET_HOST");
_Static_assert(!(HAS_MPU && TARGET_ARMV6M),
               "HAS_MPU is not supported on TARGET_ARMV6M");
_Static_assert(!(HAS_FPU && TARGET_ARMV6M),
               "HAS_FPU is not supported on TARGET_ARMV6M");
_Static_assert(HAS_FPU == 0 || HAS_FPU == 1, "HAS_FPU must be 0 or 1");
_Static_assert(HAS_MPU == 0 || HAS_MPU == 1, "HAS_MPU must be 0 or 1");
_Static_assert(COUNTER_BITS == 32 || COUNTER_BITS == 64,
               "COUNTER_BITS must be 32 or 64");
_Static_assert(COUNTER_HZ >= 1000000ULL && (COUNTER_HZ % 1000000ULL) == 0ULL,
               "COUNTER_HZ must be a positive multiple of 1,000,000 Hz");
_Static_assert(MAX_PRIORITIES >= 2 && MAX_PRIORITIES <= 32,
               "MAX_PRIORITIES must be in [2, 32] for 32-bit bitmap");
_Static_assert(MAX_TASKS >= 2 && MAX_TASKS <= 255,
               "MAX_TASKS must be in [2, 255] (slot 0 is idle / TASK_NONE sentinel)");
_Static_assert(ENABLE_SYNC == 0 || ENABLE_SYNC == 1, "ENABLE_SYNC must be 0 or 1");
_Static_assert(ENABLE_PI == 0 || ENABLE_PI == 1, "ENABLE_PI must be 0 or 1");
_Static_assert(ENABLE_RR == 0 || ENABLE_RR == 1, "ENABLE_RR must be 0 or 1");
_Static_assert(ENABLE_TIMERS == 0 || ENABLE_TIMERS == 1, "ENABLE_TIMERS must be 0 or 1");
_Static_assert(ENABLE_CONDVAR == 0 || ENABLE_CONDVAR == 1, "ENABLE_CONDVAR must be 0 or 1");
_Static_assert(ENABLE_EVENT == 0 || ENABLE_EVENT == 1, "ENABLE_EVENT must be 0 or 1");
_Static_assert(ENABLE_TASK_EXIT == 0 || ENABLE_TASK_EXIT == 1,
               "ENABLE_TASK_EXIT must be 0 or 1");
_Static_assert(UNIQUE_PRIORITIES == 0 || UNIQUE_PRIORITIES == 1,
               "UNIQUE_PRIORITIES must be 0 or 1");
_Static_assert(!ENABLE_PI || ENABLE_SYNC,
               "ENABLE_PI=1 requires ENABLE_SYNC=1");
_Static_assert(!ENABLE_RR || ENABLE_TIMERS,
               "ENABLE_RR=1 requires ENABLE_TIMERS=1");
_Static_assert(!ENABLE_CONDVAR || ENABLE_SYNC,
               "ENABLE_CONDVAR=1 requires ENABLE_SYNC=1");
_Static_assert(ENABLE_DYN_TASK == 0 || ENABLE_DYN_TASK == 1,
               "ENABLE_DYN_TASK must be 0 or 1");
_Static_assert(MAX_DYNAMIC_TASKS >= 0 && MAX_DYNAMIC_TASKS < MAX_TASKS,
               "MAX_DYNAMIC_TASKS must be in [0, MAX_TASKS - 1]");
_Static_assert(!ENABLE_DYN_TASK || MAX_DYNAMIC_TASKS >= 1,
               "ENABLE_DYN_TASK=1 requires MAX_DYNAMIC_TASKS >= 1");
_Static_assert(ENABLE_TASK_JOIN == 0 || ENABLE_TASK_JOIN == 1,
               "ENABLE_TASK_JOIN must be 0 or 1");
_Static_assert(ENABLE_TASK_ERRNO == 0 || ENABLE_TASK_ERRNO == 1,
               "ENABLE_TASK_ERRNO must be 0 or 1");
_Static_assert(ENABLE_STACK_GUARD == 0 || ENABLE_STACK_GUARD == 1,
               "ENABLE_STACK_GUARD must be 0 or 1");
_Static_assert(!UNIQUE_PRIORITIES || MAX_TASKS <= 32,
               "UNIQUE_PRIORITIES=1 requires MAX_TASKS <= 32 for 32-bit ready mask");
_Static_assert(!(UNIQUE_PRIORITIES && (ENABLE_PI || ENABLE_RR || ENABLE_DYN_TASK)),
               "UNIQUE_PRIORITIES=1 is incompatible with ENABLE_PI, ENABLE_RR, or ENABLE_DYN_TASK");
#ifdef ENABLE_APP_SPAWN
_Static_assert(!(UNIQUE_PRIORITIES && ENABLE_APP_SPAWN),
               "UNIQUE_PRIORITIES=1 is incompatible with ENABLE_APP_SPAWN");
#endif
_Static_assert(DEFAULT_STACK_SIZE >= 512u, "DEFAULT_STACK_SIZE must be >= 512 bytes");
_Static_assert((DEFAULT_STACK_SIZE % TASK_STACK_ALIGN) == 0u,
               "DEFAULT_STACK_SIZE must be a multiple of TASK_STACK_ALIGN");
_Static_assert(IDLE_STACK_SIZE >= 256u, "IDLE_STACK_SIZE must be >= 256 bytes");
_Static_assert((IDLE_STACK_SIZE % TASK_STACK_ALIGN) == 0u,
               "IDLE_STACK_SIZE must be a multiple of TASK_STACK_ALIGN");
_Static_assert(RR_SLICE_US >= 0 && RR_SLICE_US <= 10000000ULL,
               "RR_SLICE_US must be in [0, 10000000]");
_Static_assert(KERNEL_IRQ_PRIO >= 0x10u && KERNEL_IRQ_PRIO <= 0xE0u &&
                   (KERNEL_IRQ_PRIO & 0x0Fu) == 0u,
               "KERNEL_IRQ_PRIO must be in [0x10, 0xE0] and 4-bit aligned");
_Static_assert((TASK_STACK_ALIGN & (TASK_STACK_ALIGN - 1u)) == 0u &&
                   TASK_STACK_ALIGN >= ABI_STACK_ALIGN &&
                   TASK_STACK_ALIGN >= ARCH_EXC_STACK_ALIGN,
               "TASK_STACK_ALIGN must be power-of-2 and >= ABI/exception alignment");

#ifdef ENABLE_HOOKS
_Static_assert(ENABLE_HOOKS == 0 || ENABLE_HOOKS == 1, "ENABLE_HOOKS must be 0 or 1");
#endif
#ifdef ENABLE_APP_SPAWN
_Static_assert(ENABLE_APP_SPAWN == 0 || ENABLE_APP_SPAWN == 1,
               "ENABLE_APP_SPAWN must be 0 or 1");
_Static_assert(MAX_SPAWN_SLOTS >= 0 && MAX_SPAWN_SLOTS <= 64,
               "MAX_SPAWN_SLOTS must be in [0, 64]");
_Static_assert(!ENABLE_APP_SPAWN || MAX_SPAWN_SLOTS >= 0,
               "MAX_SPAWN_SLOTS must be non-negative");
#endif
#ifdef ENABLE_POSIX
_Static_assert(ENABLE_POSIX == 0 || ENABLE_POSIX == 1, "ENABLE_POSIX must be 0 or 1");
#endif
#ifdef ENABLE_DEVFS
_Static_assert(ENABLE_DEVFS == 0 || ENABLE_DEVFS == 1, "ENABLE_DEVFS must be 0 or 1");
_Static_assert(MAX_FILES >= 0 && MAX_FILES <= 256, "MAX_FILES must be in [0, 256]");
#endif
#ifdef ENABLE_LIBC
_Static_assert(ENABLE_LIBC == 0 || ENABLE_LIBC == 1, "ENABLE_LIBC must be 0 or 1");
_Static_assert(ENABLE_PRINTF_64 == 0 || ENABLE_PRINTF_64 == 1,
               "ENABLE_PRINTF_64 must be 0 or 1");
_Static_assert(PRINTF_BUF_SIZE >= 16 && PRINTF_BUF_SIZE <= 4096,
               "PRINTF_BUF_SIZE must be in [16, 4096]");
#endif

#endif /* __ASSEMBLER__ */

#endif /* CONFIG_CHECK_H */
