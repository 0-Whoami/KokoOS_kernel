# Independent Kernel Makefile (host unit tests and cross-arch static library)
# Requires only POSIX shell, GNU Make, and C compiler (zero Python or OS deps).

TARGET         ?= armv7em_qemu
BUILD          ?= release
KERNEL_MODULES ?=
TOOLCHAIN      ?= clang
ENABLE_LTO     ?= 1
HOST_PLATFORM  ?= posix
HOST_PLATFORM_WINDOWS := $(if $(filter windows,$(HOST_PLATFORM)),1,0)
HOST_FAST_CONTEXT ?= 1
HOST_BOARD_PLATFORM_SRC := ../boards/host/src/host_platform_posix.cpp
ifeq ($(HOST_PLATFORM_WINDOWS),1)
HOST_BOARD_PLATFORM_SRC := ../boards/host/src/host_platform_windows.cpp
endif

include module.mk

VALID_TARGETS := host armv7em_qemu armv6m_qemu armv7r_qemu riscv32_qemu
VALID_BUILDS  := debug release
VALID_MODULES := $(KERNEL_VALID_MODULES)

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
TARGET_ARMV7EM := 0
TARGET_ARMV6M  := 0
TARGET_ARMV7R  := 0
TARGET_RISCV   := 0
COUNTER_HZ         ?= 1000000ULL
MAX_TASKS          ?= 32
DEFAULT_STACK_SIZE ?= 65536u
IDLE_STACK_SIZE    ?= 8192u
HAS_FPU            ?= 0
else ifeq ($(TARGET),armv6m_qemu)
CPU_ARCH       := arm/armv6m
CROSS_COMPILE  ?= arm-none-eabi-
ARM_CPU        ?= cortex-m0
LLVM_TRIPLE    ?= armv6m-none-eabi
ARCH_CPU_FLAGS := -mcpu=$(ARM_CPU) -mthumb -mfloat-abi=soft
TARGET_ARMV7EM := 0
TARGET_ARMV6M  := 1
TARGET_ARMV7R  := 0
TARGET_RISCV   := 0
COUNTER_HZ         ?= 25000000ULL
MAX_TASKS          ?= 16
DEFAULT_STACK_SIZE ?= 2048u
IDLE_STACK_SIZE    ?= 512u
HAS_FPU            ?= 0
else ifeq ($(TARGET),armv7r_qemu)
CPU_ARCH       := arm/armv7r
CROSS_COMPILE  ?= arm-none-eabi-
HAS_FPU        ?= 1
ifeq ($(HAS_FPU),1)
LLVM_TRIPLE    ?= armv7r-none-eabihf
ARCH_CPU_FLAGS := -mcpu=cortex-r5 -marm -mfpu=vfpv3-d16 -mfloat-abi=hard
else
LLVM_TRIPLE    ?= armv7r-none-eabi
ARCH_CPU_FLAGS := -mcpu=cortex-r5 -marm -mfloat-abi=soft
endif
TARGET_ARMV7EM := 0
TARGET_ARMV6M  := 0
TARGET_ARMV7R  := 1
TARGET_RISCV   := 0
COUNTER_HZ         ?= 25000000ULL
MAX_TASKS          ?= 16
DEFAULT_STACK_SIZE ?= 2048u
IDLE_STACK_SIZE    ?= 512u
else ifeq ($(TARGET),riscv32_qemu)
CPU_ARCH       := riscv/rv32
CROSS_COMPILE  ?= riscv32-unknown-elf-
RISCV_ARCH     ?= rv32imac
RISCV_ABI      ?= ilp32
LLVM_TRIPLE    ?= riscv32-unknown-elf
ARCH_CPU_FLAGS := -march=$(RISCV_ARCH) -mabi=$(RISCV_ABI)
TARGET_ARMV7EM := 0
TARGET_ARMV6M  := 0
TARGET_ARMV7R  := 0
TARGET_RISCV   := 1
COUNTER_HZ         ?= 10000000ULL
MAX_TASKS          ?= 16
DEFAULT_STACK_SIZE ?= 2048u
IDLE_STACK_SIZE    ?= 512u
HAS_FPU            ?= 0
else
CPU_ARCH       := arm/armv7em
CROSS_COMPILE  ?= arm-none-eabi-
LLVM_TRIPLE    ?= armv7em-none-eabihf
ARCH_CPU_FLAGS := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
TARGET_ARMV7EM := 1
TARGET_ARMV6M  := 0
TARGET_ARMV7R  := 0
TARGET_RISCV   := 0
COUNTER_HZ         ?= 25000000ULL
MAX_TASKS          ?= 16
DEFAULT_STACK_SIZE ?= 2048u
IDLE_STACK_SIZE    ?= 512u
HAS_FPU            ?= 1
endif

COUNTER_BITS    ?= 32
MAX_PRIORITIES  ?= 32
HAS_MPU         ?= 0
KERNEL_IRQ_PRIO ?= 0x80

SET_TOOL = $(if $(filter command line environment,$(origin $(1))),,$(eval $(1) := $(2)))

ifeq ($(TOOLCHAIN),clang)
LLVM_FLAG := $(if $(LLVM_TRIPLE),--target=$(LLVM_TRIPLE),)
$(call SET_TOOL,CC,clang $(LLVM_FLAG))
$(call SET_TOOL,CXX,clang++ $(LLVM_FLAG))
$(call SET_TOOL,AS,clang $(LLVM_FLAG))
$(call SET_TOOL,AR,$(if $(shell command -v llvm-ar 2>/dev/null),llvm-ar,$(CROSS_COMPILE)ar))
else
$(call SET_TOOL,CC,$(CROSS_COMPILE)gcc)
$(call SET_TOOL,CXX,$(CROSS_COMPILE)g++)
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

BUILD_DEBUG           := $(if $(filter debug,$(BUILD)),1,0)
ENABLE_RUNTIME_CHECKS ?= $(if $(filter debug,$(BUILD)),1,0)
ENABLE_SYNC           := $(if $(filter sync,$(KERNEL_MODULES)),1,0)
ENABLE_DYN_TASK       := $(if $(filter dyn_task,$(KERNEL_MODULES)),1,0)
MAX_DYNAMIC_TASKS     ?= $(if $(filter 1,$(ENABLE_DYN_TASK)),4,0)
ENABLE_TASK_JOIN      := $(if $(filter join,$(KERNEL_MODULES)),1,0)
ENABLE_TASK_ERRNO     := $(if $(filter task_errno,$(KERNEL_MODULES)),1,0)
ENABLE_STACK_GUARD    := $(if $(filter stack_guard,$(KERNEL_MODULES)),1,0)
ENABLE_PI             ?= 0
ENABLE_TIMERS         ?= 1
ENABLE_CONDVAR        ?= $(ENABLE_SYNC)
ENABLE_EVENT          ?= 1
ENABLE_TASK_EXIT      ?= $(if $(filter 1,$(ENABLE_TASK_JOIN) $(ENABLE_APP_SPAWN) $(ENABLE_DYN_TASK)),1,0)

CSTD       ?= -std=c2x
CXXSTD     ?= -std=c++20
OPT_LEVEL  ?= $(if $(filter host,$(CPU_ARCH)),-O2,-Os)
COMMON_WARN_FLAGS := -Wall -Wextra -Werror -Wshadow
WARN_FLAGS := $(COMMON_WARN_FLAGS) -Wmissing-prototypes -Wstrict-prototypes
SEC_FLAGS  := -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables -fno-math-errno
CXX_FLAGS_NOSTD := -fno-exceptions -fno-rtti -fno-threadsafe-statics
LTO_FLAGS  := $(if $(filter 1,$(ENABLE_LTO)),-flto,)

ifeq ($(CPU_ARCH),host)
CFLAGS       := $(CSTD) $(OPT_LEVEL) -g $(WARN_FLAGS) $(SEC_FLAGS) $(LTO_FLAGS)
CXXFLAGS     := $(CXXSTD) $(OPT_LEVEL) -g $(COMMON_WARN_FLAGS) $(CXX_FLAGS_NOSTD) $(SEC_FLAGS) $(LTO_FLAGS)
HAL_CFLAGS   := $(CFLAGS) -D_GNU_SOURCE
HAL_CXXFLAGS := $(CXXFLAGS) -D_GNU_SOURCE
LDFLAGS      := -Wl,--gc-sections $(LTO_FLAGS)
else
CFLAGS       := $(CSTD) $(ARCH_CPU_FLAGS) $(OPT_LEVEL) -g -ffreestanding $(WARN_FLAGS) $(SEC_FLAGS) $(LTO_FLAGS)
CXXFLAGS     := $(CXXSTD) $(ARCH_CPU_FLAGS) $(OPT_LEVEL) -g -ffreestanding $(COMMON_WARN_FLAGS) $(CXX_FLAGS_NOSTD) $(SEC_FLAGS) $(LTO_FLAGS)
HAL_CFLAGS   := $(CFLAGS)
HAL_CXXFLAGS := $(CXXFLAGS)
LDFLAGS      := $(ARCH_CPU_FLAGS) -nostdlib -Wl,--gc-sections $(LTO_FLAGS)
endif
ASFLAGS    := -x assembler-with-cpp $(ARCH_CPU_FLAGS) -g

MOD_FLAG_DEFS := \
	-DTARGET_ARMV7EM=$(TARGET_ARMV7EM) \
	-DTARGET_ARMV6M=$(TARGET_ARMV6M) \
	-DTARGET_ARMV7R=$(TARGET_ARMV7R) \
	-DTARGET_RISCV=$(TARGET_RISCV) \
	-DBUILD_DEBUG=$(BUILD_DEBUG) \
	-DENABLE_RUNTIME_CHECKS=$(ENABLE_RUNTIME_CHECKS) \
	-DENABLE_SYNC=$(ENABLE_SYNC) \
	-DENABLE_DYN_TASK=$(ENABLE_DYN_TASK) \
	-DMAX_DYNAMIC_TASKS=$(MAX_DYNAMIC_TASKS) \
	-DENABLE_TASK_JOIN=$(ENABLE_TASK_JOIN) \
	-DENABLE_TASK_ERRNO=$(ENABLE_TASK_ERRNO) \
	-DENABLE_STACK_GUARD=$(ENABLE_STACK_GUARD) \
	-DENABLE_PI=$(ENABLE_PI) \
	-DENABLE_TIMERS=$(ENABLE_TIMERS) \
	-DENABLE_CONDVAR=$(ENABLE_CONDVAR) \
	-DENABLE_EVENT=$(ENABLE_EVENT) \
	-DENABLE_TASK_EXIT=$(ENABLE_TASK_EXIT)

# Only compile selected module .c files (unselected modules are never compiled)
SELECTED_MOD_SRCS := $(foreach m,$(KERNEL_MODULES),$(KERNEL_MOD_SRC_$(m)))
CORE_SRCS         := $(KERNEL_CORE_SRCS) $(KERNEL_ARCH_C_SRCS_$(CPU_ARCH)) $(KERNEL_ARCH_S_SRCS_$(CPU_ARCH))
ALL_SRCS          := $(CORE_SRCS) $(SELECTED_MOD_SRCS)
OBJS              := $(patsubst %,$(OBJ_DIR)/%.o,$(basename $(ALL_SRCS)))
DEPS              := $(OBJS:.o=.d) $(OBJ_DIR)/tests/test_kernel.d $(OBJ_DIR)/tests/bench_kernel.d

INC_FLAGS := -I$(KERNEL_CONFIG_INC) -Iinclude -Iarch/$(CPU_ARCH)/include -Isrc/ports/$(if $(filter host,$(CPU_ARCH)),host,embedded)

.PHONY: all lib test bench modules-list clean FORCE

all: $(KERNEL_LIB)
lib: $(KERNEL_LIB)

modules-list:
	@printf 'Valid KERNEL_MODULES: %s\n' '$(VALID_MODULES)'
	@printf 'Selected KERNEL_MODULES: %s\n' '$(if $(strip $(KERNEL_MODULES)),$(KERNEL_MODULES),(none))'

FORCE:

KCFG_KEYS := \
	TARGET_ARMV7EM TARGET_ARMV6M TARGET_ARMV7R TARGET_RISCV \
	BUILD_DEBUG ENABLE_RUNTIME_CHECKS COUNTER_HZ COUNTER_BITS \
	MAX_TASKS MAX_PRIORITIES DEFAULT_STACK_SIZE IDLE_STACK_SIZE \
	ENABLE_SYNC ENABLE_DYN_TASK MAX_DYNAMIC_TASKS \
	ENABLE_TASK_JOIN ENABLE_TASK_ERRNO ENABLE_STACK_GUARD \
	ENABLE_PI ENABLE_TIMERS ENABLE_CONDVAR ENABLE_EVENT \
	ENABLE_TASK_EXIT \
	HOST_PLATFORM_WINDOWS HOST_FAST_CONTEXT \
	HAS_FPU HAS_MPU KERNEL_IRQ_PRIO
KCFG_SIG := $(strip $(foreach k,$(KCFG_KEYS),$(k)=$($(k))))
KBUILD_SIG := $(TARGET)|$(BUILD)|$(TOOLCHAIN)|$(KCFG_SIG)|$(ENABLE_LTO)|$(KERNEL_MODULES)|KERNEL_ARCH_C_SRCS=$(KERNEL_ARCH_C_SRCS_$(CPU_ARCH))|KERNEL_ARCH_S_SRCS=$(KERNEL_ARCH_S_SRCS_$(CPU_ARCH))|CC=$(CC)|CXX=$(CXX)|CC_VERSION=$(shell $(CC) --version 2>/dev/null | sed -n '1p')|CXX_VERSION=$(shell $(CXX) --version 2>/dev/null | sed -n '1p')|AS=$(AS)|AR=$(AR)|CFLAGS=$(CFLAGS)|CXXFLAGS=$(CXXFLAGS)|HAL_CFLAGS=$(HAL_CFLAGS)|HAL_CXXFLAGS=$(HAL_CXXFLAGS)|ASFLAGS=$(ASFLAGS)|LDFLAGS=$(LDFLAGS)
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
$(foreach k,$(KCFG_KEYS),$(file >>$(KERNEL_CONFIG_INC)/config.h,#define $(k) $($(k))))
$(file >>$(KERNEL_CONFIG_INC)/config.h,#endif)
endif
endif
endif

$(KERNEL_CONFIG_INC)/config.h: Makefile module.mk
	@mkdir -p $(dir $@)
	@printf '%s\n' '#ifndef CONFIG_H' '#define CONFIG_H' > $@.tmp
	@$(foreach k,$(KCFG_KEYS),printf '#define $(k) %s\n' '$($(k))' >> $@.tmp;)
	@printf '%s\n' '#endif' >> $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@; rm -f $@.tmp
	$(file >$(KERNEL_CONFIG_INC)/.config.sig,$(KCFG_SIG))

$(OBJ_DIR)/arch/$(CPU_ARCH)/src/%.o: arch/$(CPU_ARCH)/src/%.cpp $(KERNEL_CONFIG_INC)/config.h $(KBUILD_SIG_FILE)
	@mkdir -p $(dir $@)
	@$(CXX) $(HAL_CXXFLAGS) $(INC_FLAGS) -MMD -MP -c $< -o $@

$(OBJ_DIR)/%.o: %.cpp $(KERNEL_CONFIG_INC)/config.h $(KBUILD_SIG_FILE)
	@mkdir -p $(dir $@)
	@$(CXX) $(CXXFLAGS) $(INC_FLAGS) -MMD -MP -c $< -o $@

$(OBJ_DIR)/%.o: %.S $(KERNEL_CONFIG_INC)/config.h $(KBUILD_SIG_FILE)
	@mkdir -p $(dir $@)
	@$(AS) $(ASFLAGS) $(INC_FLAGS) -MMD -MP -c $< -o $@

$(KERNEL_LIB): $(OBJS)
	@mkdir -p $(dir $@)
	@rm -f $@
	@$(AR) rcs $@ $^

ifeq ($(TARGET),host)
TEST_MODULES := sync dyn_task join task_errno stack_guard
TEST_FLAGS   := ENABLE_PI=1 ENABLE_TIMERS=1 ENABLE_CONDVAR=1 ENABLE_EVENT=1 ENABLE_TASK_EXIT=1

test:
	@$(MAKE) --no-print-directory TARGET=host BUILD=$(BUILD) TOOLCHAIN=$(TOOLCHAIN) KERNEL_MODULES="" OUT_DIR=$(OUT_DIR)/core-only $(OUT_DIR)/core-only/libkernel.a
	@$(MAKE) --no-print-directory TARGET=host BUILD=$(BUILD) TOOLCHAIN=$(TOOLCHAIN) KERNEL_MODULES="$(TEST_MODULES)" $(TEST_FLAGS) OUT_DIR=$(OUT_DIR) run-test

.PHONY: run-test
run-test: $(KERNEL_LIB) $(KERNEL_CONFIG_INC)/config.h tests/tcbs.ld $(HOST_BOARD_PLATFORM_SRC)
	@mkdir -p $(OBJ_DIR)/tests
	@$(CXX) $(HAL_CXXFLAGS) $(INC_FLAGS) $(MOD_FLAG_DEFS) -c $(HOST_BOARD_PLATFORM_SRC) -o $(OBJ_DIR)/tests/host_platform.o
	@$(CC) $(HAL_CFLAGS) $(INC_FLAGS) $(MOD_FLAG_DEFS) -MMD -MP -MF $(OBJ_DIR)/tests/test_kernel.d \
		tests/test_kernel.c $(OBJ_DIR)/tests/host_platform.o $(KERNEL_LIB) -Ttests/tcbs.ld $(LDFLAGS) -o $(TEST_BIN)
	@./$(TEST_BIN)

bench:
	@$(MAKE) --no-print-directory TARGET=host BUILD=release TOOLCHAIN=$(TOOLCHAIN) KERNEL_MODULES="$(TEST_MODULES)" $(TEST_FLAGS) OUT_DIR=$(OUT_DIR) run-bench

.PHONY: run-bench
run-bench: $(KERNEL_LIB) $(KERNEL_CONFIG_INC)/config.h tests/tcbs.ld $(HOST_BOARD_PLATFORM_SRC)
	@mkdir -p $(OBJ_DIR)/tests
	@$(CXX) $(HAL_CXXFLAGS) $(INC_FLAGS) $(MOD_FLAG_DEFS) -c $(HOST_BOARD_PLATFORM_SRC) -o $(OBJ_DIR)/tests/host_platform.o
	@$(CC) $(HAL_CFLAGS) $(INC_FLAGS) $(MOD_FLAG_DEFS) -MMD -MP -MF $(OBJ_DIR)/tests/bench_kernel.d \
		tests/bench_kernel.c $(OBJ_DIR)/tests/host_platform.o $(KERNEL_LIB) -Ttests/tcbs.ld $(LDFLAGS) -o $(BENCH_BIN)
	@./$(BENCH_BIN)
else
test bench:
	$(error "Kernel host tests require TARGET=host")
endif

clean:
	@rm -rf build

-include $(DEPS)
