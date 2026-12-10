/**
 * @file kernel/tests/bench_kernel.c
 * @brief Standalone kernel and acceleration microbenchmark suite (zero production overhead).
 */

#include "accel.h"
#include "arch.h"
#include "pthread.h"
#include "sched.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if TARGET_HOST
#include <time.h>
extern int clock_gettime(int clk_id, struct timespec *tp);
#endif

/** @brief Number of timing samples collected per benchmark. */
#define BENCH_SAMPLES 25
/** @brief Warmup rounds executed before recording samples. */
#define BENCH_WARMUP  5

/** @brief Volatile sink preventing dead-code elimination of benchmark results. */
static volatile uintptr_t bench_sink;

/**
 * @brief Returns current high-resolution timestamp in nanoseconds (host) or CPU cycles (ARM).
 * @return Monotonic counter value.
 */
static inline uint64_t bench_now(void)
{
#if TARGET_HOST
    struct timespec ts;
    clock_gettime(1 /* CLOCK_MONOTONIC */, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#elif TARGET_ARMV7EM
    return (uint64_t)(*(volatile uint32_t *)0xE0001004u); /* DWT_CYCCNT */
#else
    return (uint64_t)arch_tick_now();
#endif
}

/**
 * @brief Initializes cycle counter hardware on ARMv7E-M when available.
 */
static void bench_timer_init(void)
{
#if TARGET_ARMV7EM
    *(volatile uint32_t *)0xE000EDFCu |= (1u << 24); /* CoreDebug DEMCR.TRCENA */
    *(volatile uint32_t *)0xE0001004u = 0u;          /* DWT_CYCCNT = 0 */
    *(volatile uint32_t *)0xE0001000u |= 1u;         /* DWT_CTRL.CYCCNTENA */
#endif
}

/**
 * @brief In-place insertion sort for small sample arrays.
 * @param arr Sample array to sort ascending.
 * @param n   Number of elements in @p arr.
 */
static void sort_u64(uint64_t *arr, size_t n)
{
    for (size_t i = 1; i < n; i++) {
        uint64_t key = arr[i];
        size_t j = i;
        while (j > 0 && arr[j - 1] > key) {
            arr[j] = arr[j - 1];
            j--;
        }
        arr[j] = key;
    }
}

/**
 * @brief Prints median, min, p95, and max per-operation latency in nanoseconds/cycles.
 * @param name    Benchmark label.
 * @param samples Array of per-sample total elapsed ticks/ns.
 * @param count   Number of samples.
 * @param iters   Operations executed per sample.
 */
static void report_stats(const char *name, uint64_t *samples, size_t count, uint32_t iters)
{
    sort_u64(samples, count);
    double inv = 1.0 / (double)iters;
    double med = (double)samples[count / 2u] * inv;
    double mn  = (double)samples[0] * inv;
    double p95 = (double)samples[(count * 95u) / 100u] * inv;
    double mx  = (double)samples[count - 1u] * inv;
    const char *unit = TARGET_HOST ? "ns/op" : "cyc/op";
    printf("  %-30s med=%8.2f  min=%8.2f  p95=%8.2f  max=%8.2f %s\n",
           name, med, mn, p95, mx, unit);
}

/**
 * @brief Measures empty timer read/loop calibration overhead.
 */
static void bench_calibration(void)
{
    uint64_t samples[BENCH_SAMPLES];
    const uint32_t iters = 2000u;
    for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
        uint64_t t0 = bench_now();
        for (uint32_t i = 0; i < iters; i++) {
            __asm__ volatile("" ::: "memory");
        }
        uint64_t dt = bench_now() - t0;
        if (s >= 0) {
            samples[s] = dt;
        }
    }
    report_stats("calib_empty_loop", samples, BENCH_SAMPLES, iters);
}

/**
 * @brief Measures software/hardware accel_crc32() throughput over a 1 KiB buffer.
 */
static void bench_accel_crc32(void)
{
    static uint8_t buf[1024];
    for (size_t i = 0; i < sizeof(buf); i++) {
        buf[i] = (uint8_t)(i * 17u + 3u);
    }
    uint64_t samples[BENCH_SAMPLES];
    const uint32_t iters = 200u;
    for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
        uint32_t crc = 0u;
        uint64_t t0 = bench_now();
        for (uint32_t i = 0; i < iters; i++) {
            crc = accel_crc32(crc, buf, sizeof(buf));
        }
        uint64_t dt = bench_now() - t0;
        bench_sink = crc;
        if (s >= 0) {
            samples[s] = dt;
        }
    }
    report_stats("accel_crc32_1024B", samples, BENCH_SAMPLES, iters);
}

/** @brief Shared mutex exercised by uncontended mutex microbenchmark. */
static pthread_mutex_t bench_mtx = PTHREAD_MUTEX_INITIALIZER;
/** @brief Ping-pong shared turn flag and sync primitives. */
static pthread_mutex_t pp_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  pp_cv  = PTHREAD_COND_INITIALIZER;
static volatile int    pp_turn;
static volatile int    pp_stop;

/**
 * @brief Worker thread alternating turns with the driver via pthread_cond_wait().
 * @param arg Unused argument.
 * @return NULL always.
 */
static void *pp_cond_worker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&pp_mtx);
    while (!pp_stop) {
        while (pp_turn != 1 && !pp_stop) {
            pthread_cond_wait(&pp_cv, &pp_mtx);
        }
        if (pp_stop) {
            break;
        }
        pp_turn = 0;
        pthread_cond_signal(&pp_cv);
    }
    pthread_mutex_unlock(&pp_mtx);
    return NULL;
}

/** @brief Yield ping-pong iteration budget. */
static volatile uint32_t yield_pp_iters;

/**
 * @brief Equal-priority peer yielding back to the benchmark driver.
 * @param arg Unused argument.
 * @return NULL always.
 */
static void *yield_peer_worker(void *arg)
{
    (void)arg;
    for (uint32_t i = 0; i < yield_pp_iters; i++) {
        sched_yield();
    }
    return NULL;
}

/**
 * @brief High-priority preemption task woken by driver via condvar.
 */
static pthread_mutex_t pre_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  pre_cv  = PTHREAD_COND_INITIALIZER;
static volatile int    pre_go;
static volatile int    pre_stop;
static volatile uint64_t pre_t_wake;

static void *preempt_worker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&pre_mtx);
    while (!pre_stop) {
        while (!pre_go && !pre_stop) {
            pthread_cond_wait(&pre_cv, &pre_mtx);
        }
        if (pre_stop) {
            break;
        }
        pre_t_wake = bench_now();
        pre_go = 0;
    }
    pthread_mutex_unlock(&pre_mtx);
    return NULL;
}

/**
 * @brief Scheduler task executing kernel scheduler and sync microbenchmarks.
 * @param arg Unused argument.
 * @return NULL always.
 */
static void *kernel_bench_driver(void *arg)
{
    (void)arg;
    uint64_t samples[BENCH_SAMPLES];

    /* 1. No-op sched_yield() when sole runnable task */
    {
        const uint32_t iters = 1000u;
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            uint64_t t0 = bench_now();
            for (uint32_t i = 0; i < iters; i++) {
                sched_yield();
            }
            uint64_t dt = bench_now() - t0;
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        report_stats("sched_yield_noop", samples, BENCH_SAMPLES, iters);
    }

    /* 2. Same-priority 2-task yield round-trip */
    {
        const uint32_t iters = 500u;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setpriority(&attr, 12u);
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            yield_pp_iters = iters;
            pthread_t peer = 0;
            pthread_create(&peer, &attr, yield_peer_worker, NULL);
            uint64_t t0 = bench_now();
            for (uint32_t i = 0; i < iters; i++) {
                sched_yield();
            }
            uint64_t dt = bench_now() - t0;
            pthread_join(peer, NULL);
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        report_stats("ctx_switch_yield_roundtrip", samples, BENCH_SAMPLES, iters);
    }

    /* 3. Uncontended mutex lock + unlock */
    {
        const uint32_t iters = 2000u;
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            uint64_t t0 = bench_now();
            for (uint32_t i = 0; i < iters; i++) {
                pthread_mutex_lock(&bench_mtx);
                pthread_mutex_unlock(&bench_mtx);
            }
            uint64_t dt = bench_now() - t0;
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        report_stats("mutex_uncontended_lock_unlock", samples, BENCH_SAMPLES, iters);
    }

    /* 4. Condvar ping-pong (2 tasks) */
    {
        const uint32_t iters = 300u;
        pp_turn = 0;
        pp_stop = 0;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setpriority(&attr, 12u);
        pthread_t worker = 0;
        pthread_create(&worker, &attr, pp_cond_worker, NULL);
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            uint64_t t0 = bench_now();
            pthread_mutex_lock(&pp_mtx);
            for (uint32_t i = 0; i < iters; i++) {
                pp_turn = 1;
                pthread_cond_signal(&pp_cv);
                while (pp_turn == 1) {
                    pthread_cond_wait(&pp_cv, &pp_mtx);
                }
            }
            pthread_mutex_unlock(&pp_mtx);
            uint64_t dt = bench_now() - t0;
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        pthread_mutex_lock(&pp_mtx);
        pp_stop = 1;
        pthread_cond_signal(&pp_cv);
        pthread_mutex_unlock(&pp_mtx);
        pthread_join(worker, NULL);
        report_stats("condvar_pingpong_roundtrip", samples, BENCH_SAMPLES, iters);
    }

    /* 5. High-priority preemption wakeup latency */
    {
        pre_go = 0;
        pre_stop = 0;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setpriority(&attr, 4u); /* Strictly higher than driver (12) */
        pthread_t hi = 0;
        pthread_create(&hi, &attr, preempt_worker, NULL);
        sched_yield();
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            pthread_mutex_lock(&pre_mtx);
            pre_go = 1;
            uint64_t t0 = bench_now();
            pthread_cond_signal(&pre_cv);
            pthread_mutex_unlock(&pre_mtx);
            uint64_t dt = (pre_t_wake > t0) ? (pre_t_wake - t0) : 0u;
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        pthread_mutex_lock(&pre_mtx);
        pre_stop = 1;
        pthread_cond_signal(&pre_cv);
        pthread_mutex_unlock(&pre_mtx);
        pthread_join(hi, NULL);
        report_stats("preempt_cond_wake_latency", samples, BENCH_SAMPLES, 1u);
    }

    return NULL;
}

/**
 * @brief Entry point for the standalone kernel benchmark suite.
 * @return 0 on completion.
 */
int main(void)
{
    bench_timer_init();
    printf("=== KokoOS Kernel Benchmark (sizeof(task_t)=%zu) ===\n", sizeof(task_t));
    bench_calibration();
    bench_accel_crc32();

    sched_init();
    pthread_t drv = 0;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setpriority(&attr, 12u);
    pthread_create(&drv, &attr, kernel_bench_driver, NULL);
    sched_start();
    pthread_join(drv, NULL);
    return 0;
}
