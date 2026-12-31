# Kernel component manifest (shared by root build and standalone kernel/Makefile).

KERNEL_VALID_MODULES := sync dyn_task join task_errno stack_guard

DEP_NODES += kernel.sync kernel.dyn_task kernel.join kernel.task_errno kernel.stack_guard
DEP_kernel_sync        :=
DEP_kernel_dyn_task    :=
DEP_kernel_join        :=
DEP_kernel_task_errno  :=
DEP_kernel_stack_guard :=

APP_REQ_TOKENS += sync ipc timers dyn_task join task_errno stack_guard
APP_REQ_sync        := kernel.sync
APP_REQ_ipc         := kernel.sync
APP_REQ_timers      :=
APP_REQ_dyn_task    := kernel.dyn_task
APP_REQ_join        := kernel.join
APP_REQ_task_errno  := kernel.task_errno
APP_REQ_stack_guard := kernel.stack_guard

KERNEL_CORE_SRCS := src/sched.cpp src/event.cpp

KERNEL_MOD_SRC_sync        := src/sync.cpp
KERNEL_MOD_SRC_dyn_task    := src/dyn_task.cpp
KERNEL_MOD_SRC_join        := src/task_join.cpp
KERNEL_MOD_SRC_task_errno  := src/task_errno.cpp
KERNEL_MOD_SRC_stack_guard := src/stack_guard.cpp

KERNEL_ARCH_C_SRCS_host        := arch/host/src/arch.cpp src/sched_port_host.cpp
ifeq ($(HOST_PLATFORM_WINDOWS),1)
KERNEL_ARCH_S_SRCS_host        := arch/host/src/context_win64.S
else ifeq ($(HOST_FAST_CONTEXT),1)
KERNEL_ARCH_S_SRCS_host        := arch/host/src/context_x86_64.S
else
KERNEL_ARCH_S_SRCS_host        :=
endif
KERNEL_ARCH_C_SRCS_arm/armv7em := arch/arm/armv7em/src/arch.cpp src/sched_port_embedded.cpp
KERNEL_ARCH_S_SRCS_arm/armv7em := arch/arm/armv7em/src/context.S
KERNEL_ARCH_C_SRCS_arm/armv6m  := arch/arm/armv6m/src/arch.cpp src/sched_port_embedded.cpp
KERNEL_ARCH_S_SRCS_arm/armv6m  := arch/arm/armv6m/src/context.S
KERNEL_ARCH_C_SRCS_arm/armv7r  := arch/arm/armv7r/src/arch.cpp src/sched_port_embedded.cpp
KERNEL_ARCH_S_SRCS_arm/armv7r  := arch/arm/armv7r/src/context.S
KERNEL_ARCH_C_SRCS_riscv/rv32  := arch/riscv/rv32/src/arch.cpp src/sched_port_embedded.cpp
KERNEL_ARCH_S_SRCS_riscv/rv32  := arch/riscv/rv32/src/context.S

KERNEL_KEYS := \
	TARGET_ARMV7EM TARGET_ARMV6M TARGET_ARMV7R TARGET_RISCV \
	BUILD_DEBUG ENABLE_RUNTIME_CHECKS \
	ENABLE_SYNC ENABLE_DYN_TASK MAX_DYNAMIC_TASKS \
	ENABLE_TASK_JOIN ENABLE_TASK_ERRNO ENABLE_STACK_GUARD \
	ENABLE_PI ENABLE_TIMERS ENABLE_CONDVAR ENABLE_EVENT \
	ENABLE_TASK_EXIT HOST_PLATFORM_WINDOWS HOST_FAST_CONTEXT
