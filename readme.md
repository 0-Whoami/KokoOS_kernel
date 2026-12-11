<img style="width:100%" src="./docs/name.svg" alt="Koko">

<p align="center">
  A minimal, deterministic RTOS kernel for resource-constrained devices.<br>
  Used as the core submodule in <a href="https://github.com/0-Whoami/KokoOS">KokoOS</a><br>
  <a href="./docs/architecture.md">Architecture</a> ·
  <a href="./docs/scheduler-and-sync.md">Scheduler &amp; Sync</a> ·
  <a href="./docs/arch-porting.md">Arch Porting</a>
</p>

## Highlights

- **Standalone & Zero-Dependency**: `kernel/` never includes OS-layer (`fs/`, `drivers/`, `init/`, `usr/include/`) or application headers. Verify it anytime with `make test` from the KokoOS root.
- **O(1) Priority Bitmap Scheduler**: Up to `MAX_PRIORITIES` (`<= 32`) levels with `arch_count_trailing_zeros32()`, O(1) bitmask slot allocation (`MAX_TASKS <= 32`), optional round-robin (`SCHED_ROUND_ROBIN`, `SCHED_RR_TICKS`), no-switch fast-path, and absolute `wake_tick`-sorted sleep.
- **Zero-Unused-Overhead Memory Model**: `task_slots[MAX_TASKS]` (`MAX_TASKS <= 254`, `uint8_t` slot indices) pairs with static caller-supplied TCBs (`sched_task_create_static()`, `TASK_STACK_ALIGN`, `TASK_STACK_DEFINE()`, `TASK_DEFINE()`), a dedicated `idle_stack[IDLE_STACK_SIZE]`, and an opt-in dynamic pool (`MAX_DYNAMIC_TASKS`, `0` = `0` bytes `.bss`)—zero `malloc`.
- **Compact POSIX Threads & Sync**: 5-byte `pthread_mutex_t` (`MUTEX_DEFINE()`, optional `MUTEX_PRIORITY_INHERIT`), 2-byte `pthread_cond_t` (`COND_DEFINE()`, `ENABLE_CONDVAR`), `pthread_create`/`join`/`detach` (`ENABLE_TASK_JOIN`), and per-task `errno` (`ENABLE_TASK_ERRNO`).
- **Low-Latency ARMv7E-M & Stack Protection**: `arch_irq_lock()`, `arch_irq_unlock()`, `arch_yield()`, and `arch_tick_now()` inline via `arch_inline.h` (`BASEPRI` = `KERNEL_IRQ_PRIO` for zero-latency high-priority ISRs), with an inline assembly `PendSV_Handler` swap when `!(HAS_MPU || ENABLE_STACK_GUARD)`, plus opt-in `0xA5A55A5Au` stack canary checks (`ENABLE_STACK_GUARD`) and region-7 32-byte MPU stack guards (`HAS_MPU`).
- **Compile-Time Hardware Acceleration**: `include/accel.h` resolves `HAS_CRC` (or `CRC32_FAST=1` nibble / `CRC32_FAST=2` 256-entry byte LUT), `HAS_DMA`, and `HAS_DSP` at compile time with zero runtime overhead.

## Layout

| Path | Purpose |
|------|---------|
| `arch/` | CPU backends (`host/`, `arm/armv7em/`) |
| `include/` | Public kernel headers (`arch.h`, `accel.h`, `sched.h`, `pthread.h`, `errno.h`, `config_defaults.h`) |
| `src/` | Core implementation (`sched.c`, `pthread.c`) |
| `tests/` | Standalone verification suite (`test_kernel.c`, `bench_kernel.c`) |
| `docs/` | Kernel architecture, scheduler, and porting specifications |

## Build & Test

From the KokoOS root:

```sh
# Run standalone kernel unit tests on Linux host
make test

# Cross-build the full OS for ARMv7E-M (requires arm-none-eabi-gcc)
make ARCH=arm

# Generate Doxygen API & internal reference HTML (requires doxygen)
make docs
```
