# KokoOS Kernel Architecture

`KokoOS_kernel` is an independent microkernel/RTOS core designed to run standalone (tested via `tests/test_kernel.c`) or embedded as a Git submodule inside the OS.

## Independence Guarantee

- Zero dependencies on filesystems, drivers, userland libc, or application descriptors.
- All configuration comes from compile-time macros with safe fallbacks in `include/config_defaults.h`.
- Sleep/wake notifications use weak hooks (`sched_on_sleep_enter`, `sched_on_sleep_exit`) gated by `#if ENABLE_SLEEP_HOOKS`.

## Compile-Time Hardware Acceleration (`include/accel.h`)

| Primitive | Hardware Flag | Fallback When `0` |
|-----------|---------------|-------------------|
| `accel_crc32` | `HAS_CRC` | Inline software CRC-32 loop |
| `accel_copy` | `HAS_DMA` | `__builtin_memcpy` |
| `accel_dot_i16` | `HAS_DSP` | Scalar `int32_t` multiply-accumulate |

Every primitive resolves at compile time with zero runtime branch or vtable overhead.
