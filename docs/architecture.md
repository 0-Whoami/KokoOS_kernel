# KokoOS Kernel Architecture

`KokoOS_kernel` is an independent RTOS microkernel designed to run standalone (verified by `tests/test_kernel.c`) or embedded as a Git submodule inside KokoOS.

---

## 1. Independence Guarantee

- **Zero upward dependencies**: `kernel/src/` and `kernel/include/` never include headers from `usr/include/`, `fs/`, `drivers/`, `init/`, or `apps/`.
- **Compile-time configuration**: All sizes and feature flags come from `config.h` (if present via `__has_include("config.h")`) with safe fallbacks and `_Static_assert` checks in `include/config_defaults.h`.
- **Weak sleep hooks**: When `ENABLE_SLEEP_HOOKS=1`, the kernel invokes weak `sched_on_sleep_enter()` and `sched_on_sleep_exit()` callbacks around `arch_idle_sleep()`. The OS layer (`init/main.c`) overrides them; standalone kernel tests use the weak no-op defaults.

---

## 2. Static Pools & `config_defaults.h` Invariants

All kernel state is statically allocated at compile time:

| Invariant | `_Static_assert` Rule |
|-----------|-----------------------|
| Priority levels | `MAX_PRIORITIES >= 2 && MAX_PRIORITIES <= 32` |
| Task slots | `MAX_TASKS >= 2` (slot `0` is reserved for the idle task) |
| Tick rate | `TICK_HZ >= 1` |
| Stack size | `DEFAULT_STACK_SIZE >= 512` |

---

## 3. Compile-Time Hardware Acceleration (`include/accel.h`)

Hardware acceleration resolves **strictly at compile time** via `#if`:

| Primitive | Signature | Hardware Flag | Fallback When `0` |
|-----------|-----------|---------------|-------------------|
| `accel_crc32` | `uint32_t accel_crc32(uint32_t seed, const void *data, size_t bytes)` | `HAS_CRC=1` -> `arch_accel_crc32()` | Inline software CRC-32 (`0xEDB88320u`) |
| `accel_copy` | `void accel_copy(void *dst, const void *src, size_t bytes)` | `HAS_DMA=1` -> `arch_accel_copy()` | `__builtin_memcpy` |
| `accel_dot_i16` | `int32_t accel_dot_i16(const int16_t *a, const int16_t *b, size_t count)` | `HAS_DSP=1 && TARGET_ARMV7EM=1` -> ARM `smlad` | Scalar `int32_t` multiply-accumulate |

Disabled accelerators emit zero extra instructions, branches, or function-pointer tables.
