# Kernel component manifest (shared by root build and standalone kernel/Makefile).

KERNEL_VALID_MODULES := sync dyn_task join task_errno stack_guard

KERNEL_CORE_SRCS := src/sched.c src/event.c

KERNEL_MOD_SRC_sync        := src/sync.c
KERNEL_MOD_SRC_dyn_task    := src/dyn_task.c
KERNEL_MOD_SRC_join        := src/task_join.c
KERNEL_MOD_SRC_task_errno  := src/task_errno.c
KERNEL_MOD_SRC_stack_guard := src/stack_guard.c

KERNEL_ARCH_C_SRCS_host        := arch/host/src/arch.c
KERNEL_ARCH_S_SRCS_host        := arch/host/src/context_x86_64.S
KERNEL_ARCH_C_SRCS_arm/armv7em := arch/arm/armv7em/src/arch.c
KERNEL_ARCH_S_SRCS_arm/armv7em := arch/arm/armv7em/src/context.S
KERNEL_ARCH_C_SRCS_arm/armv6m  := arch/arm/armv6m/src/arch.c
KERNEL_ARCH_S_SRCS_arm/armv6m  := arch/arm/armv6m/src/context.S

KERNEL_KEYS := \
	TARGET_ARMV7EM TARGET_ARMV6M BUILD_DEBUG ENABLE_RUNTIME_CHECKS \
	ENABLE_SYNC ENABLE_DYN_TASK MAX_DYNAMIC_TASKS \
	ENABLE_TASK_JOIN ENABLE_TASK_ERRNO ENABLE_STACK_GUARD RR_SLICE_US \
	ENABLE_PI ENABLE_RR ENABLE_TIMERS ENABLE_CONDVAR ENABLE_EVENT \
	ENABLE_TASK_EXIT UNIQUE_PRIORITIES
