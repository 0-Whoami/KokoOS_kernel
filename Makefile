# Independent Kernel Makefile (host unit tests and cross-arch static library)
# Requires only POSIX shell, GNU Make, and C compiler (zero Python or OS deps).

TARGET         ?= host
BUILD          ?= debug
KERNEL_MODULES ?=
TOOLCHAIN      ?= gcc
ENABLE_LTO     ?= 0

VALID_TARGETS := host armv7em_qemu
VALID_BUILDS  := debug release
VALID_MODULES := sync dyn_task join task_errno stack_guard periodic_tick

ifeq ($(filter $(TARGET),$(VALID_TARGETS)),)
$(error Unsupported TARGET='$(TARGET)'; expected one of: $(VALID_TARGETS))
endif
ifeq ($(filter $(BUILD),$(VALID_BUILDS)),)
$(error Unsupported BUILD='$(BUILD)'; expected one of: $(VALID_BUILDS))
endif
INVALID_MODS := $(filter-out $(VALID_MODULES),$(KERNEL_MODULES))
ifneq ($(strip $(INVALID_MODS)),)
$(error Unknown KERNEL_MODULES: '$(INVALID_MODS)'; valid: $(VALID_MODULES))
endif

# Reject duplicate module names
$(foreach m,$(KERNEL_MODULES),$(if $(word 2,$(filter $(m),$(KERNEL_MODULES))),$(error Duplicate KERNEL_MODULES entry: '$(m)'),))

ifeq ($(TARGET),host)
CPU_ARCH       := host
CROSS_COMPILE  ?=
LLVM_TRIPLE    ?=
ARCH_CPU_FLAGS :=
TARGET_HOST    := 1
TARGET_ARMV7EM := 0
else
CPU_ARCH       := arm/armv7em
CROSS_COMPILE  ?= arm-none-eabi-
LLVM_TRIPLE    ?= armv7em-none-eabihf
ARCH_CPU_FLAGS := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
TARGET_HOST    := 0
TARGET_ARMV7EM := 1
endif

SET_TOOL = $(if $(filter command line environment,$(origin $(1))),,$(eval $(1) := $(2)))

ifeq ($(TOOLCHAIN),clang)
LLVM_FLAG := $(if $(LLVM_TRIPLE),--target=$(LLVM_TRIPLE),)
$(call SET_TOOL,CC,clang $(LLVM_FLAG))
$(call SET_TOOL,AS,clang $(LLVM_FLAG))
$(call SET_TOOL,AR,$(if $(shell command -v llvm-ar 2>/dev/null),llvm-ar,$(CROSS_COMPILE)ar))
else
$(call SET_TOOL,CC,$(CROSS_COMPILE)gcc)
$(call SET_TOOL,AS,$(CROSS_COMPILE)gcc)
ifeq ($(ENABLE_LTO),1)
$(call SET_TOOL,AR,$(CROSS_COMPILE)gcc-ar)
else
$(call SET_TOOL,AR,$(CROSS_COMPILE)ar)
endif
endif

OUT_DIR           ?= build/$(TARGET)/$(TOOLCHAIN)/$(BUILD)
OBJ_DIR           := $(OUT_DIR)/obj
KERNEL_CONFIG_INC ?= $(OUT_DIR)/config_include
KERNEL_LIB        := $(OUT_DIR)/libkernel.a
TEST_BIN          := $(OUT_DIR)/test_kernel
BENCH_BIN         := $(OUT_DIR)/bench_kernel

BUILD_DEBUG          := $(if $(filter debug,$(BUILD)),1,0)
ENABLE_SYNC          := $(if $(filter sync,$(KERNEL_MODULES)),1,0)
ENABLE_DYN_TASK      := $(if $(filter dyn_task,$(KERNEL_MODULES)),1,0)
ENABLE_TASK_JOIN     := $(if $(filter join,$(KERNEL_MODULES)),1,0)
ENABLE_TASK_ERRNO    := $(if $(filter task_errno,$(KERNEL_MODULES)),1,0)
ENABLE_STACK_GUARD   := $(if $(filter stack_guard,$(KERNEL_MODULES)),1,0)
ENABLE_PERIODIC_TICK := $(if $(filter periodic_tick,$(KERNEL_MODULES)),1,0)

CSTD      ?= -std=c2x
OPT_LEVEL ?= $(if $(filter host,$(CPU_ARCH)),-O2,-Os)
WARN_FLAGS := -Wall -Wextra -Werror -Wmissing-prototypes -Wstrict-prototypes -Wshadow
SEC_FLAGS  := -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-math-errno
LTO_FLAGS  := $(if $(filter 1,$(ENABLE_LTO)),-flto,)

ifeq ($(CPU_ARCH),host)
CFLAGS     := $(CSTD) $(OPT_LEVEL) -g $(WARN_FLAGS) $(SEC_FLAGS) $(LTO_FLAGS)
HAL_CFLAGS := $(CFLAGS) -D_GNU_SOURCE
LDFLAGS    := -Wl,--gc-sections $(LTO_FLAGS)
else
CFLAGS     := $(CSTD) $(ARCH_CPU_FLAGS) $(OPT_LEVEL) -g -ffreestanding $(WARN_FLAGS) $(SEC_FLAGS) $(LTO_FLAGS)
HAL_CFLAGS := $(CFLAGS)
LDFLAGS    := $(ARCH_CPU_FLAGS) -nostdlib -Wl,--gc-sections $(LTO_FLAGS)
endif
ASFLAGS    := -x assembler-with-cpp $(ARCH_CPU_FLAGS) -g

MOD_FLAG_DEFS := \
	-DTARGET_HOST=$(TARGET_HOST) \
	-DTARGET_ARMV7EM=$(TARGET_ARMV7EM) \
	-DBUILD_DEBUG=$(BUILD_DEBUG) \
	-DENABLE_SYNC=$(ENABLE_SYNC) \
	-DENABLE_DYN_TASK=$(ENABLE_DYN_TASK) \
	-DENABLE_TASK_JOIN=$(ENABLE_TASK_JOIN) \
	-DENABLE_TASK_ERRNO=$(ENABLE_TASK_ERRNO) \
	-DENABLE_STACK_GUARD=$(ENABLE_STACK_GUARD) \
	-DENABLE_PERIODIC_TICK=$(ENABLE_PERIODIC_TICK)

# Only compile selected module .c files (unselected modules are never compiled)
MODULE_MAP_sync          := modules/sync.c
MODULE_MAP_dyn_task      := modules/dyn_task.c
MODULE_MAP_join          := modules/task_join.c
MODULE_MAP_task_errno    := modules/task_errno.c
MODULE_MAP_stack_guard   := modules/stack_guard.c
MODULE_MAP_periodic_tick := modules/periodic_tick.c

SELECTED_MOD_SRCS := $(foreach m,$(KERNEL_MODULES),$(MODULE_MAP_$(m)))
CORE_SRCS         := src/sched.c $(wildcard arch/$(CPU_ARCH)/*.c arch/$(CPU_ARCH)/*.S)
ALL_SRCS          := $(CORE_SRCS) $(SELECTED_MOD_SRCS)
OBJS              := $(patsubst %,$(OBJ_DIR)/%.o,$(basename $(ALL_SRCS)))
DEPS              := $(OBJS:.o=.d) $(OBJ_DIR)/tests/test_kernel.d $(OBJ_DIR)/tests/bench_kernel.d

INC_FLAGS := -I$(KERNEL_CONFIG_INC) -Iinclude

.PHONY: all lib test bench modules-list clean FORCE

all: $(KERNEL_LIB)
lib: $(KERNEL_LIB)

modules-list:
	@printf 'Valid KERNEL_MODULES: %s\n' '$(VALID_MODULES)'
	@printf 'Selected KERNEL_MODULES: %s\n' '$(if $(strip $(KERNEL_MODULES)),$(KERNEL_MODULES),(none))'

FORCE:

KCFG_SIG := $(TARGET_HOST):$(TARGET_ARMV7EM):$(BUILD_DEBUG):$(ENABLE_SYNC):$(ENABLE_DYN_TASK):$(ENABLE_TASK_JOIN):$(ENABLE_TASK_ERRNO):$(ENABLE_STACK_GUARD):$(ENABLE_PERIODIC_TICK)
KBUILD_SIG := $(TARGET)|$(BUILD)|$(TOOLCHAIN)|$(KCFG_SIG)|$(ENABLE_LTO)|$(KERNEL_MODULES)|CC=$(CC)|CC_VERSION=$(shell $(CC) --version 2>/dev/null | sed -n '1p')|AS=$(AS)|AR=$(AR)|CFLAGS=$(CFLAGS)|HAL_CFLAGS=$(HAL_CFLAGS)|ASFLAGS=$(ASFLAGS)|LDFLAGS=$(LDFLAGS)
KBUILD_SIG_FILE := $(OUT_DIR)/.kernel-build.sig

ifneq ($(filter clean,$(MAKECMDGOALS)),clean)
KBUILD_PREV := $(if $(wildcard $(KBUILD_SIG_FILE)),$(file < $(KBUILD_SIG_FILE)),)
ifneq ($(KBUILD_SIG),$(KBUILD_PREV))
$(shell mkdir -p $(OUT_DIR))
$(file >$(KBUILD_SIG_FILE),$(KBUILD_SIG))
endif
endif

# Standalone kernel builds own KERNEL_CONFIG_INC under build/; parent OS builds supply a prebuilt config.h.
ifeq ($(origin KERNEL_CONFIG_INC),file)
ifneq ($(filter-out clean modules-list,$(if $(MAKECMDGOALS),$(MAKECMDGOALS),all)),)
KCFG_PREV := $(if $(wildcard $(KERNEL_CONFIG_INC)/.config.sig),$(file < $(KERNEL_CONFIG_INC)/.config.sig),)
ifneq ($(KCFG_SIG),$(KCFG_PREV))
$(shell mkdir -p $(KERNEL_CONFIG_INC))
$(file >$(KERNEL_CONFIG_INC)/.config.sig,$(KCFG_SIG))
$(file >$(KERNEL_CONFIG_INC)/config.h,#ifndef CONFIG_H)
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define CONFIG_H)
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define TARGET_HOST $(TARGET_HOST))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define TARGET_ARMV7EM $(TARGET_ARMV7EM))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define BUILD_DEBUG $(BUILD_DEBUG))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define ENABLE_SYNC $(ENABLE_SYNC))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define ENABLE_DYN_TASK $(ENABLE_DYN_TASK))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define ENABLE_TASK_JOIN $(ENABLE_TASK_JOIN))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define ENABLE_TASK_ERRNO $(ENABLE_TASK_ERRNO))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define ENABLE_STACK_GUARD $(ENABLE_STACK_GUARD))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#define ENABLE_PERIODIC_TICK $(ENABLE_PERIODIC_TICK))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#endif)
endif
endif
endif

$(KERNEL_CONFIG_INC)/config.h: Makefile
	@mkdir -p $(dir $@)
	@printf '%s\n' \
		'#ifndef CONFIG_H' \
		'#define CONFIG_H' \
		'#define TARGET_HOST $(TARGET_HOST)' \
		'#define TARGET_ARMV7EM $(TARGET_ARMV7EM)' \
		'#define BUILD_DEBUG $(BUILD_DEBUG)' \
		'#define ENABLE_SYNC $(ENABLE_SYNC)' \
		'#define ENABLE_DYN_TASK $(ENABLE_DYN_TASK)' \
		'#define ENABLE_TASK_JOIN $(ENABLE_TASK_JOIN)' \
		'#define ENABLE_TASK_ERRNO $(ENABLE_TASK_ERRNO)' \
		'#define ENABLE_STACK_GUARD $(ENABLE_STACK_GUARD)' \
		'#define ENABLE_PERIODIC_TICK $(ENABLE_PERIODIC_TICK)' \
		'#endif' > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@; rm -f $@.tmp
	$(file >$(KERNEL_CONFIG_INC)/.config.sig,$(KCFG_SIG))

$(OBJ_DIR)/arch/$(CPU_ARCH)/%.o: arch/$(CPU_ARCH)/%.c $(KERNEL_CONFIG_INC)/config.h $(KBUILD_SIG_FILE)
	@mkdir -p $(dir $@)
	@$(CC) $(HAL_CFLAGS) $(INC_FLAGS) -MMD -MP -c $< -o $@

$(OBJ_DIR)/%.o: %.c $(KERNEL_CONFIG_INC)/config.h $(KBUILD_SIG_FILE)
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) $(INC_FLAGS) -MMD -MP -c $< -o $@

$(OBJ_DIR)/%.o: %.S $(KERNEL_CONFIG_INC)/config.h $(KBUILD_SIG_FILE)
	@mkdir -p $(dir $@)
	@$(AS) $(ASFLAGS) $(INC_FLAGS) -MMD -MP -c $< -o $@

$(KERNEL_LIB): $(OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(AR) rcs $@ $^

ifeq ($(TARGET),host)
TEST_MODULES := sync dyn_task join task_errno stack_guard

test:
	@$(MAKE) --no-print-directory TARGET=host BUILD=$(BUILD) TOOLCHAIN=$(TOOLCHAIN) KERNEL_MODULES="" OUT_DIR=$(OUT_DIR)/core-only $(OUT_DIR)/core-only/libkernel.a
	@$(MAKE) --no-print-directory TARGET=host BUILD=$(BUILD) TOOLCHAIN=$(TOOLCHAIN) KERNEL_MODULES="$(TEST_MODULES)" OUT_DIR=$(OUT_DIR) run-test

.PHONY: run-test
run-test: $(KERNEL_LIB) $(KERNEL_CONFIG_INC)/config.h
	@mkdir -p $(OBJ_DIR)/tests
	@$(CC) $(CFLAGS) $(INC_FLAGS) $(MOD_FLAG_DEFS) -MMD -MP -MF $(OBJ_DIR)/tests/test_kernel.d \
		tests/test_kernel.c $(KERNEL_LIB) $(LDFLAGS) -o $(TEST_BIN)
	@./$(TEST_BIN)

bench:
	@$(MAKE) --no-print-directory TARGET=host BUILD=release TOOLCHAIN=$(TOOLCHAIN) KERNEL_MODULES="$(TEST_MODULES)" OUT_DIR=$(OUT_DIR) run-bench

.PHONY: run-bench
run-bench: $(KERNEL_LIB) $(KERNEL_CONFIG_INC)/config.h
	@mkdir -p $(OBJ_DIR)/tests
	@$(CC) $(CFLAGS) $(INC_FLAGS) $(MOD_FLAG_DEFS) -MMD -MP -MF $(OBJ_DIR)/tests/bench_kernel.d \
		tests/bench_kernel.c $(KERNEL_LIB) $(LDFLAGS) -o $(BENCH_BIN)
	@./$(BENCH_BIN)
else
test bench:
	$(error "Kernel host tests require TARGET=host")
endif

clean:
	@rm -rf build

-include $(DEPS)
