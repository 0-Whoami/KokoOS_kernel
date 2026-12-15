/**
 * @file kernel/tests/bench_kernel.c
 * @brief Standalone kernel and acceleration microbenchmark suite using native kernel APIs.
 */

#include "accel.h"
#include "arch.h"
#include "sched.h"
#include "kernel_sync.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if TARGET_HOST
#include <time.h>
extern int clock_gettime(int clk_id, struct timespec *tp);
#endif

#define BENCH_SAMPLES 25
#define BENCH_WARMUP  5

static volatile uintptr_t bench_sink;

static inline uint64_t bench_now(void)
{
#if TARGET_HOST
    struct timespec ts;
    clock_gettime(1, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
#else
    return arch_counter_read();
#endif
}

static void sort_u64(uint64_t *arr, size_t n)
{
    for (size_t i = 1u; i < n; i++) {
        uint64_t key = arr[i];
        size_t   j   = i;
        while (j > 0u && arr[j - 1u] > key) {
            arr[j] = arr[j - 1u];
            j--;
        }
        arr[j] = key;
    }
}

static void report_stats(const char *name, uint64_t *samples, size_t count, uint32_t iters)
{
    sort_u64(samples, count);
    double      inv  = 1.0 / (double)iters;
    double      med  = (double)samples[count / 2u] * inv;
    double      mn   = (double)samples[0] * inv;
    double      p95  = (double)samples[(count * 95u) / 100u] * inv;
    double      mx   = (double)samples[count - 1u] * inv;
    const char *unit = TARGET_HOST ? "ns/op" : "ticks/op";
    printf("  %-30s med=%8.2f  min=%8.2f  p95=%8.2f  max=%8.2f %s\n",
           name, med, mn, p95, mx, unit);
}

static void bench_calibration(void)
{
    uint64_t       samples[BENCH_SAMPLES];
    const uint32_t iters = 2000u;
    for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
        uint64_t t0 = bench_now();
        for (uint32_t i = 0u; i < iters; i++) {
            __asm__ volatile("" ::: "memory");
        }
        uint64_t dt = bench_now() - t0;
        if (s >= 0) {
            samples[s] = dt;
        }
    }
    report_stats("calib_empty_loop", samples, BENCH_SAMPLES, iters);
}

static void bench_accel_crc32(void)
{
    static uint8_t buf[1024];
    for (size_t i = 0u; i < sizeof(buf); i++) {
        buf[i] = (uint8_t)(i * 17u + 3u);
    }
    uint64_t       samples[BENCH_SAMPLES];
    const uint32_t iters = 200u;
    for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
        uint32_t crc = 0u;
        uint64_t t0  = bench_now();
        for (uint32_t i = 0u; i < iters; i++) {
            crc = accel_crc32(crc, buf, sizeof(buf));
        }
        uint64_t dt = bench_now() - t0;
        bench_sink  = crc;
        if (s >= 0) {
            samples[s] = dt;
        }
    }
    report_stats("accel_crc32_1024B", samples, BENCH_SAMPLES, iters);
}

static MUTEX_DEFINE(bench_mtx);
static MUTEX_DEFINE(pp_mtx);
static COND_DEFINE(pp_cv);
static volatile int      pp_turn;
static volatile int      pp_stop;
static volatile uint32_t yield_pp_iters;

static void *pp_cond_worker(void *arg)
{
    (void)arg;
    mutex_lock(&pp_mtx);
    while (!pp_stop) {
        while (pp_turn != 1 && !pp_stop) {
            cond_wait(&pp_cv, &pp_mtx);
        }
        if (pp_stop) {
            break;
        }
        pp_turn = 0;
        cond_signal(&pp_cv);
    }
    mutex_unlock(&pp_mtx);
    return NULL;
}

static void *yield_peer_worker(void *arg)
{
    (void)arg;
    for (uint32_t i = 0u; i < yield_pp_iters; i++) {
        task_yield();
    }
    return NULL;
}

static void *kernel_bench_driver(void *arg)
{
    (void)arg;
    uint64_t samples[BENCH_SAMPLES];

    {
        const uint32_t iters = 1000u;
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            uint64_t t0 = bench_now();
            for (uint32_t i = 0u; i < iters; i++) {
                task_yield();
            }
            uint64_t dt = bench_now() - t0;
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        report_stats("task_yield_noop", samples, BENCH_SAMPLES, iters);
    }

    {
        const uint32_t iters = 500u;
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            yield_pp_iters = iters;
            task_id_t peer = 0u;
            task_create(&peer, NULL, 0u, 12u, 0u, yield_peer_worker, NULL);
            uint64_t t0 = bench_now();
            for (uint32_t i = 0u; i < iters; i++) {
                task_yield();
            }
            uint64_t dt = bench_now() - t0;
            task_join(peer, NULL);
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        report_stats("ctx_switch_yield_roundtrip", samples, BENCH_SAMPLES, iters);
    }

    {
        const uint32_t iters = 2000u;
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            uint64_t t0 = bench_now();
            for (uint32_t i = 0u; i < iters; i++) {
                mutex_lock(&bench_mtx);
                mutex_unlock(&bench_mtx);
            }
            uint64_t dt = bench_now() - t0;
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        report_stats("mutex_uncontended_lock_unlock", samples, BENCH_SAMPLES, iters);
    }

    {
        const uint32_t iters = 300u;
        pp_turn              = 0;
        pp_stop              = 0;
        task_id_t worker     = 0u;
        task_create(&worker, NULL, 0u, 12u, 0u, pp_cond_worker, NULL);
        for (int s = -BENCH_WARMUP; s < BENCH_SAMPLES; s++) {
            uint64_t t0 = bench_now();
            mutex_lock(&pp_mtx);
            for (uint32_t i = 0u; i < iters; i++) {
                pp_turn = 1;
                cond_signal(&pp_cv);
                while (pp_turn == 1) {
                    cond_wait(&pp_cv, &pp_mtx);
                }
            }
            mutex_unlock(&pp_mtx);
            uint64_t dt = bench_now() - t0;
            if (s >= 0) {
                samples[s] = dt;
            }
        }
        mutex_lock(&pp_mtx);
        pp_stop = 1;
        cond_signal(&pp_cv);
        mutex_unlock(&pp_mtx);
        task_join(worker, NULL);
        report_stats("cond_ping_pong", samples, BENCH_SAMPLES, iters);
    }

    return NULL;
}

int main(void)
{
    printf("Kernel Microbenchmarks (COUNTER_HZ=%llu)\n", (unsigned long long)COUNTER_HZ);
    bench_calibration();
    bench_accel_crc32();

    sched_init();
    task_id_t drv = 0u;
    task_create(&drv, NULL, 0u, 12u, 0u, kernel_bench_driver, NULL);
    sched_start();
    task_join(drv, NULL);
    return 0;
}
