#ifndef CONFIG_DEFAULTS_H
#define CONFIG_DEFAULTS_H

#if defined(__has_include)
#if __has_include("config.h")
#include "config.h"
#endif
#endif

#ifndef TARGET_HOST
#define TARGET_HOST 0
#endif

#ifndef TARGET_ARMV7EM
#define TARGET_ARMV7EM 0
#endif

#ifndef TICK_HZ
#define TICK_HZ 1000
#endif

#ifndef MAX_TASKS
#define MAX_TASKS 16
#endif

#ifndef MAX_DYNAMIC_TASKS
#define MAX_DYNAMIC_TASKS 8
#endif

#ifndef MAX_PRIORITIES
#define MAX_PRIORITIES 32
#endif

#ifndef MAX_FILES
#define MAX_FILES 16
#endif

#ifndef DEFAULT_STACK_SIZE
#define DEFAULT_STACK_SIZE 2048
#endif

#ifndef IDLE_STACK_SIZE
#if TARGET_HOST
#define IDLE_STACK_SIZE 8192
#else
#define IDLE_STACK_SIZE 512
#endif
#endif

#ifndef SCHED_ROUND_ROBIN
#define SCHED_ROUND_ROBIN 1
#endif

#ifndef MUTEX_PRIORITY_INHERIT
#define MUTEX_PRIORITY_INHERIT 1
#endif

#ifndef ENABLE_APP_HOOKS
#define ENABLE_APP_HOOKS 1
#endif

#ifndef ENABLE_SLEEP_HOOKS
#define ENABLE_SLEEP_HOOKS 1
#endif

#ifndef ENABLE_EVENTS
#define ENABLE_EVENTS 1
#endif

#ifndef ENABLE_PRINTF_64
#define ENABLE_PRINTF_64 0
#endif

#ifndef ENABLE_TASK_JOIN
#define ENABLE_TASK_JOIN 1
#endif

#ifndef ENABLE_TASK_ERRNO
#define ENABLE_TASK_ERRNO 1
#endif

#ifndef ENABLE_CONDVAR
#define ENABLE_CONDVAR 1
#endif

#ifndef HAS_FPU
#define HAS_FPU 0
#endif

#ifndef HAS_DMA
#define HAS_DMA 0
#endif

#ifndef HAS_DSP
#define HAS_DSP 0
#endif

#ifndef HAS_CRC
#define HAS_CRC 0
#endif

_Static_assert(MAX_PRIORITIES >= 2 && MAX_PRIORITIES <= 32,
               "MAX_PRIORITIES must be in [2, 32] for 32-bit bitmap");
_Static_assert(MAX_TASKS >= 2 && MAX_TASKS <= 254,
               "MAX_TASKS must be in [2, 254] (0xFF is TASK_NONE sentinel)");
_Static_assert(MAX_DYNAMIC_TASKS >= 0 && MAX_DYNAMIC_TASKS < MAX_TASKS,
               "MAX_DYNAMIC_TASKS must be in [0, MAX_TASKS - 1]");
_Static_assert(TICK_HZ >= 1, "TICK_HZ must be positive");
_Static_assert(DEFAULT_STACK_SIZE >= 512, "Stack too small");
_Static_assert(IDLE_STACK_SIZE >= 256, "Idle stack too small");

#endif /* CONFIG_DEFAULTS_H */
