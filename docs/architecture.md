# KokoOS Kernel Architecture

`KokoOS_kernel` is an independent RTOS microkernel designed to run standalone (verified by `tests/test_kernel.c`) or embedded as a Git submodule inside KokoOS.

### Mental Model: Zero-Unused-Overhead Static Sizing

The kernel eliminates heap allocation and unused RAM at compile time:
- **Index-based linkage (`uint8_t`, `TASK_NONE = 0xFFu`)**: Ready queues, sleep lists, mutex/condvar wait queues, and `joiner` links store 1-byte slot indices into `task_slots[MAX_TASKS]` instead of 32-bit or 64-bit pointers.
- **Static-first tasks + opt-in dynamic pool**: Static tasks (`sched_task_create_static()`) supply their own `task_t` and stack (e.g., from ELF `.bss.app_tcbs` / `.bss.app_stacks`). Setting `MAX_DYNAMIC_TASKS=0` compiles out `dyn_tasks[]` and `default_stacks[][]` completely (`0` bytes in `.bss`).
- **Feature-gated fields & code**: `ENABLE_TASK_JOIN=0`, `ENABLE_TASK_ERRNO=0`, `ENABLE_CONDVAR=0`, `MUTEX_PRIORITY_INHERIT=0`, `ENABLE_STACK_GUARD=0`, and `HAS_MPU=0` strip the corresponding fields from `task_t` and compile out unused functions/checks.

---

## 1. Independence Guarantee

- **Zero upward dependencies**: `kernel/src/` and `kernel/include/` never include headers from `usr/include/`, `fs/`, `drivers/`, `init/`, or `apps/`.
- **Compile-time configuration**: All sizes and feature flags come from `config.h` (if present via `__has_include("config.h")`) with safe fallbacks and `_Static_assert` checks in `include/config_defaults.h`.
- **Weak sleep hooks**: When `ENABLE_SLEEP_HOOKS=1`, the kernel invokes weak `sched_on_sleep_enter()` and `sched_on_sleep_exit()` callbacks around `arch_idle_sleep()`. The OS layer (`init/main.c`) overrides them; standalone kernel tests use the weak no-op defaults.

---

## 2. Static Pools, Feature Flags & `config_defaults.h` Invariants

### Kernel `.bss` Pools (`src/sched.c`)

| Pool / Object | Condition | Purpose |
|---------------|-----------|---------|
| `task_slots[MAX_TASKS]` | Always | Pointer table mapping `uint8_t` slot ID (`0..MAX_TASKS-1`) to `task_t *` (`0` = idle) |
| `idle_task` + `idle_stack[IDLE_STACK_SIZE]` | Always | Dedicated idle task TCB and `TASK_STACK_ALIGN`-aligned stack (`32` B if `HAS_MPU`, else `16` B) |
| `dyn_tasks[MAX_DYNAMIC_TASKS]` | `MAX_DYNAMIC_TASKS > 0` | Pool for `sched_task_create()` / `pthread_create()` (`0` B when `0`) |
| `default_stacks[MAX_DYNAMIC_TASKS][DEFAULT_STACK_SIZE]` | `MAX_DYNAMIC_TASKS > 0` | Default stacks when `stack_addr == NULL` (`0` B when `0`) |

### Compile-Time Feature Flags (`include/config_defaults.h`)

| Flag | Fallback | Effect When `0` |
|------|----------|-----------------|
| `MAX_DYNAMIC_TASKS` | `8` | Omits `dyn_tasks[]` and `default_stacks[][]`; `sched_task_create()` returns `EAGAIN` |
| `IDLE_STACK_SIZE` | `8192` (`TARGET_HOST`) / `512` | Sizes `idle_stack` independently of `DEFAULT_STACK_SIZE` |
| `SCHED_ROUND_ROBIN` | `1` | Disables same-priority tick rotation |
| `SCHED_RR_TICKS` | `1` | Number of ticks per equal-priority slice (`1` rotates every tick) |
| `MUTEX_PRIORITY_INHERIT` | `1` | Omits `base_priority` from `task_t` and priority boost/restore logic |
| `ENABLE_SLEEP_HOOKS` | `1` | Omits `sched_on_sleep_enter()` / `sched_on_sleep_exit()` calls in idle loop |
| `ENABLE_TASK_JOIN` | `1` | Omits `exit_value` and `joiner` from `task_t`; `sched_task_join()` / `pthread_join()` return `ENOSYS` |
| `ENABLE_TASK_ERRNO` | `1` | Omits `task_errno` from `task_t`; `errno_location()` returns `&boot_errno` |
| `ENABLE_CONDVAR` | `1` | Omits `pthread_cond_init/destroy/wait/signal/broadcast` implementations |
| `ENABLE_STACK_GUARD` | `0` | Omits `stack_base` (unless `HAS_MPU=1`), `0xA5A55A5Au` stack canary writes/checks, and `sched_on_stack_overflow()` |
| `HAS_MPU` | `0` | Disables ARMv7E-M region-7 32-byte No-Access stack guard and keeps `TASK_STACK_ALIGN` at `16` B (`32` B when `1`) |
| `KERNEL_IRQ_PRIO` | `0x80u` | Sets ARMv7E-M `BASEPRI` mask threshold used by `arch_irq_lock()` and `PendSV_Handler` |

### `_Static_assert` Invariants (`include/config_defaults.h`)

| Invariant | `_Static_assert` Rule |
|-----------|-----------------------|
| Priority levels | `MAX_PRIORITIES >= 2 && MAX_PRIORITIES <= 32` |
| Task slots | `MAX_TASKS >= 2 && MAX_TASKS <= 254` (`0xFF` is `TASK_NONE` sentinel) |
| Dynamic pool | `MAX_DYNAMIC_TASKS >= 0 && MAX_DYNAMIC_TASKS < MAX_TASKS` |
| Tick rate | `TICK_HZ >= 1` |
| Round-robin slice | `SCHED_RR_TICKS >= 1` |
| Default stack size | `DEFAULT_STACK_SIZE >= 512` |
| Idle stack size | `IDLE_STACK_SIZE >= 256` |
| Target mutual exclusion | `!(TARGET_HOST && TARGET_ARMV7EM)` |
| Host tick cap | `!(TARGET_HOST && (TICK_HZ > 1000000000L))` |
| MPU host guard | `!(HAS_MPU && TARGET_HOST)` |
| Kernel IRQ priority | `KERNEL_IRQ_PRIO >= 0x10u && KERNEL_IRQ_PRIO <= 0xE0u && (KERNEL_IRQ_PRIO & 0x0Fu) == 0u` |

---

## 3. Compile-Time Hardware Acceleration (`include/accel.h`)

Hardware acceleration resolves **strictly at compile time** via `#if`:

| Primitive | Signature | Hardware Flag | Fallback When `0` |
|-----------|-----------|---------------|-------------------|
| `accel_crc32` | `uint32_t accel_crc32(uint32_t seed, const void *data, size_t bytes)` | `HAS_CRC=1` -> `arch_accel_crc32()` | Inline software CRC-32 (`0xEDB88320u`; 64-byte nibble LUT when `CRC32_FAST=1`, 1 KiB byte LUT when `CRC32_FAST=2`) |
| `accel_copy` | `void accel_copy(void *dst, const void *src, size_t bytes)` | `HAS_DMA=1` -> `arch_accel_copy()` | `__builtin_memcpy` |
| `accel_dot_i16` | `int32_t accel_dot_i16(const int16_t *a, const int16_t *b, size_t count)` | `HAS_DSP=1 && TARGET_ARMV7EM=1` -> ARM `smlad` | Scalar `int32_t` multiply-accumulate |

Disabled accelerators emit zero extra instructions, branches, or function-pointer tables.
