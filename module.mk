# Kernel component manifest (shared by root build and standalone kernel/Makefile).

KERNEL_VALID_MODULES := sync dyn_task join task_errno stack_guard periodic_tick

KERNEL_CORE_SRCS := src/sched.c

KERNEL_MOD_SRC_sync          := modules/sync.c
KERNEL_MOD_SRC_dyn_task      := modules/dyn_task.c
KERNEL_MOD_SRC_join          := modules/task_join.c
KERNEL_MOD_SRC_task_errno    := modules/task_errno.c
KERNEL_MOD_SRC_stack_guard   := modules/stack_guard.c
KERNEL_MOD_SRC_periodic_tick := modules/periodic_tick.c

KERNEL_ARCH_C_SRCS_host          := arch/host/arch.c
KERNEL_ARCH_S_SRCS_host          :=
KERNEL_ARCH_C_SRCS_arm/armv7em   := arch/arm/armv7em/arch.c
KERNEL_ARCH_S_SRCS_arm/armv7em   := arch/arm/armv7em/context.S

KERNEL_KEYS := \
	TARGET_HOST TARGET_ARMV7EM BUILD_DEBUG \
	ENABLE_SYNC MUTEX_PRIORITY_INHERIT ENABLE_CONDVAR ENABLE_DYN_TASK \
	ENABLE_TASK_JOIN ENABLE_TASK_ERRNO ENABLE_STACK_GUARD ENABLE_PERIODIC_TICK
