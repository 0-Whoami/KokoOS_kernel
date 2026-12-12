<img style="width:100%" src="./docs/name.svg" alt="Koko">

<p align="center">
  A small, deterministic <a href="https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#rtos">RTOS</a>
  <a href="https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#kernel">kernel</a> for
  resource-constrained devices.<br>
  Used as the core <a href="https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#submodule">submodule</a>
  in <a href="https://github.com/0-Whoami/KokoOS">KokoOS</a><br>
  <a href="./docs/architecture.md">Architecture</a> ·
  <a href="./docs/scheduler-and-sync.md">Scheduler &amp; Sync</a> ·
  <a href="./docs/arch-porting.md">Architecture Porting</a>
</p>

## Mental model

The kernel lets small programs take turns using one CPU. It also provides a [mutex](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#mutex) and [condition variables](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#condition-variable) so [tasks](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#task) can coordinate.

It can run on its own or as part of KokoOS.

## Walkthrough

The [architecture guide](./docs/architecture.md) describes the kernel's task storage and its boundary with CPU-specific code. The [scheduler](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#scheduler) is described in the [scheduler and synchronization guide](./docs/scheduler-and-sync.md), which explains task selection, sleeps, joins, mutexes, and condition variables. The [porting guide](./docs/arch-porting.md) lists the functions a CPU backend must provide.

The parent KokoOS [architecture chapter](https://github.com/0-Whoami/KokoOS/blob/master/docs/internals/Architecture.md) covers the whole operating system, including its layers, boot flow, [linker sections](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#linker-section), and system-wide memory layout. This kernel documentation focuses on behavior inside the submodule and remains readable without that chapter.

## Exact specification

<details>
<summary>Kernel features, layout, and build commands</summary>

### Features

- **[Priority](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#priority) [scheduler](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#scheduler):** A 32-bit [ready-queue bitmap](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#ready-queue) selects among up to `MAX_PRIORITIES` levels. User [task slots](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#task-slot) use a bitmask when `MAX_TASKS <= 32`. Equal-priority rotation is controlled by `SCHED_ROUND_ROBIN` and `SCHED_RR_TICKS`.
- **Preallocated task storage:** `task_slots[MAX_TASKS]` indexes active tasks. [Static allocation](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#static-allocation) uses caller-supplied [TCBs](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#tcb) and stack storage. The optional [dynamic task pool](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#dynamic-task-pool) supplies dynamic TCBs and default stacks; a value of `0` omits both arrays.
- **Thread and synchronization APIs:** `pthread_create` uses the dynamic task pool; task joining is controlled by `ENABLE_TASK_JOIN`. Condition-variable functions are compiled when `ENABLE_CONDVAR` is non-zero. `MUTEX_PRIORITY_INHERIT` controls [priority inheritance](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#priority-inheritance).
- **CPU backends:** The [architecture backend](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#architecture-backend) in `arch/host/` supports standalone host tests. `arch/arm/armv7em/` supports [ARMv7E-M](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#armv7e-m), with optional [FPU](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#fpu) stacking, [MPU](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#mpu) stack protection, and [stack guards](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#stack-guard).
- **[Compile-time](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#compile-time) acceleration:** `include/accel.h` selects [CRC-32](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#crc-32), memory-copy, and signed 16-bit dot-product implementations from `HAS_CRC`, [DMA](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#dma), [DSP](https://github.com/0-Whoami/KokoOS/blob/master/docs/glossary.md#dsp), and `CRC32_FAST`.

### Layout

| Path | Purpose |
|---|---|
| `arch/` | CPU backends (`host/`, `arm/armv7em/`) |
| `include/` | Public kernel and architecture headers |
| `src/` | Scheduler and thread/synchronization implementations |
| `tests/` | Host verification and benchmark programs |
| `docs/` | Kernel architecture, scheduler, and porting guides |

### Build and test

Run these commands from the KokoOS repository root:

```sh
# Standalone kernel tests on the Linux host
make test

# Cross-build KokoOS for ARMv7E-M (requires arm-none-eabi-gcc)
make ARCH=arm

# Generate Doxygen API and internal-reference HTML (requires doxygen)
make docs
```

</details>
