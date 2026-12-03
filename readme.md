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
- **O(1) Priority Bitmap Scheduler**: Up to `MAX_PRIORITIES` (`<= 32`) levels with `arch_count_trailing_zeros32()`, optional round-robin (`SCHED_ROUND_ROBIN`), and tickless delta sleep.
- **Static Memory Model**: All `task_t` control blocks (`MAX_TASKS`) and default stacks (`DEFAULT_STACK_SIZE`) are statically allocated—zero `malloc`.
- **POSIX Threads & Sync**: `pthread_create`, `pthread_join`, `pthread_detach`, mutexes with priority inheritance (`MUTEX_PRIORITY_INHERIT`), condition variables, and per-task `errno`.
- **Compile-Time Hardware Acceleration**: `include/accel.h` resolves `HAS_CRC`, `HAS_DMA`, and `HAS_DSP` at compile time with zero runtime overhead.

## Layout

| Path | Purpose |
|------|---------|
| `arch/` | CPU backends (`host/`, `arm/armv7em/`) |
| `include/` | Public kernel headers (`arch.h`, `accel.h`, `sched.h`, `pthread.h`, `errno.h`, `config_defaults.h`) |
| `src/` | Core implementation (`sched.c`, `pthread.c`) |
| `tests/` | Standalone verification suite (`test_kernel.c`) |
| `docs/` | Kernel architecture, scheduler, and porting specifications |

## Build & Test

From the KokoOS root:

```sh
# Run standalone kernel unit tests on Linux host
make test

# Cross-build the full OS for ARMv7E-M (requires arm-none-eabi-gcc)
make ARCH=arm
```
