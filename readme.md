# KokoOS kernel

The KokoOS kernel is a fixed-memory, priority-preemptive scheduler with
thread-style APIs, mutexes, condition variables, task-local errno, and a
CPU architecture interface.

It can build as part of KokoOS or independently for host tests. It does not
provide filesystem, device, application, or heap services.

## Design

The kernel owns task slots, TCBs, stacks, ready queues, sleep state, wait
queues, and the tick clock. It uses compile-time arrays or caller-owned
storage. It does not call `malloc` or `free`.

Priority zero is highest. User tasks occupy priorities below
`MAX_PRIORITIES - 1`; the idle task owns the final priority. The ready queue
bitmap selects the highest-priority runnable task in constant time.

The architecture backend supplies:

- initial task frames;
- context switching;
- interrupt locking;
- monotonic ticks;
- idle wait;
- optional stack guards and MPU support.

## Components

| Path | Responsibility |
|---|---|
| `include/sched.h` | Task states, TCB fields, scheduler API |
| `src/sched.c` | Task storage, queues, scheduling, sleep, join, and detach |
| `include/pthread.h` | Thread, mutex, and condition-variable ABI |
| `src/pthread.c` | Thread wrappers and synchronization implementation |
| `include/arch.h` | Architecture contract |
| `arch/host/` | POSIX fiber and monotonic-time backend |
| `arch/arm/armv7em/` | ARM exception, PendSV, SysTick, FPU, and MPU backend |
| `include/accel.h` | Compile-time hardware acceleration selection |
| `tests/` | Host scheduler and synchronization tests |

## Task model

A `task_t` contains the saved stack pointer, state, priority, queue links,
optional errno, optional base priority, joiner, and exit or wake data.
`task_slots[MAX_TASKS]` maps task IDs to active TCBs. Slot zero is reserved
for the idle task.

Task creation can use:

- caller-owned TCB and stack storage;
- a dynamic TCB and optional pooled default stack.

A joinable task remains in `TASK_DEAD` until joined or detached. A detached
task reclaims storage on exit. When join support is disabled, exit reclaims
storage immediately and join returns `ENOSYS`.

## Scheduling

The scheduler maintains one FIFO ready queue per user priority. A task can
be ready, running, blocked, sleeping, or dead.

The main transitions are:

- task creation creates `TASK_READY`;
- scheduler selection changes it to `TASK_RUNNING`;
- yield or preemption returns it to `TASK_READY`;
- wait queues and join change it to `TASK_BLOCKED`;
- sleep changes it to `TASK_SLEEPING`;
- wake changes it back to `TASK_READY`;
- exit changes it to `TASK_DEAD` or releases it.

Equal-priority round-robin rotation is controlled by `SCHED_ROUND_ROBIN` and
`SCHED_RR_TICKS`. A strictly higher-priority task can preempt the running task
regardless of round-robin settings.

## Synchronization

Mutexes use task-slot FIFO wait queues and a lock owner. Locking rechecks
ownership after wake because wakeup does not transfer ownership atomically.
Optional priority inheritance temporarily raises the owner's effective
priority and restores its base priority at unlock.

Condition variables store no predicate or missed notification. Waiters
release the mutex, block, and reacquire it before returning. Callers must
check predicates in a loop while holding the mutex.

## Architecture backends

The host backend stores `ucontext_t` in each task stack and performs
synchronous `swapcontext()` switches. It derives ticks from
`CLOCK_MONOTONIC`.

The ARMv7E-M backend builds exception frames, uses PSP in Thread mode,
defers switches to PendSV, uses BASEPRI for critical sections, and advances
ticks from SysTick. Synthetic exception frames keep the stacked PC
halfword-aligned with Thumb state in xPSR; first-task launch restores the
function pointer's Thumb bit before branching. Optional FPU support saves
S16-S31; optional MPU support programs a no-access stack guard.

## Build and test

Run from the parent KokoOS repository:

```sh
make test
make bench
make ARCH=arm
make docs
```

`make test` and `make bench` require the host target. The benchmark exercises
kernel components only. `make ARCH=arm` creates the ARM image. `make docs`
runs Doxygen.

## Documentation

- [Kernel architecture](./docs/architecture.md)
- [Scheduler and synchronization](./docs/scheduler-and-sync.md)
- [Architecture porting](./docs/arch-porting.md)
- [Parent KokoOS architecture](https://github.com/0-Whoami/KokoOS/blob/master/docs/internals/Architecture.md)
