<img style="width:100%" src="./docs/name.svg" alt="Koko">

<p align="center">
  A minimal, portable RTOS kernel for low-cost devices.<br>
  Used in <a href="https://github.com/0-Whoami/KokoOS">KokoOS</a><br>
  <a href="./docs/architecture.md">Architecture</a> ·
  <a href="./docs/scheduler-and-sync.md">Scheduler &amp; Sync</a> ·
  <a href="./docs/arch-porting.md">Arch Porting</a>
</p>

> ⚠️ Early development. APIs and layout will change.

## Features

- Thin hardware abstraction (`include/arch.h`)
- Compile-time zero-overhead hardware acceleration (`include/accel.h`)
- O(1) priority bitmap scheduler (`src/sched.c`)
- POSIX `pthread`, mutex (priority inheritance), condvar, and per-task `errno`
- Native Linux host backend (`arch/host/`) + ARMv7E-M (`arch/arm/armv7em/`)

## Layout

| Path | Purpose |
|------|---------|
| `arch/` | Per-architecture code (`host/`, `arm/armv7em/`) |
| `include/` | Public kernel headers (`arch.h`, `accel.h`, `sched.h`, `pthread.h`, `errno.h`, `config_defaults.h`) |
| `src/` | Kernel implementation (`sched.c`, `pthread.c`) |
| `tests/` | Standalone verification tests (`test_kernel.c`) |
| `docs/` | Kernel documentation and assets |

## Build & Test

From the KokoOS root:

```sh
# Run standalone kernel unit tests on Linux host
make test

# Cross-build for ARMv7E-M (requires arm-none-eabi-gcc)
make ARCH=arm
```

## Design Notes

- **Portability:** all hardware access lives in `arch/`; `src/` never touches registers directly.
- **Independence:** `kernel/` never includes OS-layer or application headers.
- **Zero-cost abstractions:** unused features and absent hardware accelerators compile out via `#if` and `_Static_assert`.
