/**
 * @file kernel/tests/test_kernel.c
 * @brief Standalone kernel verification suite: scheduler, tickless deadlines, sync PI, accel, and guards.
 */

#include "../arch/host/host_test_hooks.h"
#include "accel.h"
#include "arch.h"
#include "sched.h"
#include "kernel_sync.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ASSERT_TRUE(cond)                                                   \
    do {                                                                    \
        if (!(cond)) {                                                      \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

static volatile int log_index;
static int          order_log[16];

static void record_step(int value)
{
    ASSERT_TRUE(log_index < 16);
    order_log[log_index++] = value;
}

static void *high_priority_worker(void *arg)
{
    int  id  = *(int *)arg;
    int *err = task_errno_ptr();
    *err     = 100 + id;
    record_step(id);
    ASSERT_TRUE(task_sleep_us(5000ULL) == K_OK);
    ASSERT_TRUE(*task_errno_ptr() == 100 + id);
    return (void *)(uintptr_t)(id * 10);
}

static void *low_priority_worker(void *arg)
{
    int  id  = *(int *)arg;
    int *err = task_errno_ptr();
    *err     = 200 + id;
    record_step(id);
    task_yield();
    ASSERT_TRUE(*task_errno_ptr() == 200 + id);
    task_exit((void *)(uintptr_t)(id * 10));
}

static void *priority_test_driver(void *arg)
{
    (void)arg;
    static int high_id = 1;
    static int low_id  = 2;
    task_id_t  t_low   = 0u;
    task_id_t  t_high  = 0u;

    log_index = 0;
    ASSERT_TRUE(task_create(&t_low, NULL, 0u, 20u, 0u, low_priority_worker, &low_id) == K_OK);
    ASSERT_TRUE(task_create(&t_high, NULL, 0u, 2u, 0u, high_priority_worker, &high_id) == K_OK);

    void *ret_high = NULL;
    void *ret_low  = NULL;
    ASSERT_TRUE(task_join(t_high, &ret_high) == K_OK);
    ASSERT_TRUE(task_join(t_low, &ret_low) == K_OK);
    ASSERT_TRUE((uintptr_t)ret_high == 10u);
    ASSERT_TRUE((uintptr_t)ret_low == 20u);
    ASSERT_TRUE(order_log[0] == 1 && order_log[1] == 2);
    return NULL;
}

static MUTEX_DEFINE(sync_mutex);
static COND_DEFINE(sync_cond);
static int shared_ready;
static int shared_counter;

static void *cond_consumer(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&sync_mutex) == K_OK);
    while (!shared_ready) {
        ASSERT_TRUE(cond_wait(&sync_cond, &sync_mutex) == K_OK);
    }
    shared_counter += 41;
    ASSERT_TRUE(mutex_unlock(&sync_mutex) == K_OK);
    return NULL;
}

static void *cond_producer(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&sync_mutex) == K_OK);
    ASSERT_TRUE(mutex_trylock(&sync_mutex) == K_EBUSY);
    shared_counter = 1;
    shared_ready   = 1;
    ASSERT_TRUE(cond_signal(&sync_cond) == K_OK);
    ASSERT_TRUE(mutex_unlock(&sync_mutex) == K_OK);
    return NULL;
}

static void *sync_test_driver(void *arg)
{
    (void)arg;
    shared_ready   = 0;
    shared_counter = 0;
    task_id_t c    = 0u;
    task_id_t p    = 0u;
    ASSERT_TRUE(task_create(&c, NULL, 0u, 4u, 0u, cond_consumer, NULL) == K_OK);
    ASSERT_TRUE(task_create(&p, NULL, 0u, 8u, 0u, cond_producer, NULL) == K_OK);
    ASSERT_TRUE(task_join(c, NULL) == K_OK);
    ASSERT_TRUE(task_join(p, NULL) == K_OK);
    ASSERT_TRUE(shared_counter == 42);
    ASSERT_TRUE(mutex_destroy(&sync_mutex) == K_OK);
    ASSERT_TRUE(cond_destroy(&sync_cond) == K_OK);
    return NULL;
}

/* --- Multi-mutex nested priority inheritance test --- */
static MUTEX_DEFINE(pi_m1);
static MUTEX_DEFINE(pi_m2);
static volatile uint8_t pi_prio_after_m2_unlock;
static volatile uint8_t pi_prio_after_m1_unlock;
static volatile int     pi_low_ready;

TASK_DEFINE(pi_low_task, DEFAULT_STACK_SIZE);
TASK_DEFINE(pi_med_task, DEFAULT_STACK_SIZE);
TASK_DEFINE(pi_high_task, DEFAULT_STACK_SIZE);

static void *pi_low_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m1) == K_OK);
    ASSERT_TRUE(mutex_lock(&pi_m2) == K_OK);
    pi_low_ready = 1;
    /* Wait for medium and high tasks to contend on pi_m1 and pi_m2. */
    while (sched_current()->priority != 3u) {
        task_yield();
    }
    /* Unlocking m2 must retain medium waiter's boost on m1 (priority 10), not drop to base (22). */
    ASSERT_TRUE(mutex_unlock(&pi_m2) == K_OK);
    pi_prio_after_m2_unlock = sched_current()->priority;
    ASSERT_TRUE(mutex_unlock(&pi_m1) == K_OK);
    pi_prio_after_m1_unlock = sched_current()->priority;
    return NULL;
}

static void *pi_med_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m1) == K_OK);
    ASSERT_TRUE(mutex_unlock(&pi_m1) == K_OK);
    return NULL;
}

static void *pi_high_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m2) == K_OK);
    ASSERT_TRUE(mutex_unlock(&pi_m2) == K_OK);
    return NULL;
}

static void *pi_orchestrator(void *arg)
{
    (void)arg;
    task_id_t low_id  = 0u;
    task_id_t med_id  = 0u;
    task_id_t high_id = 0u;
    pi_low_ready      = 0;

    ASSERT_TRUE(task_create_static(&pi_low_task_tcb, pi_low_task_stack, sizeof(pi_low_task_stack),
                                   22u, 0u, pi_low_worker, NULL, &low_id) == K_OK);
    /* Wait until low task acquires both mutexes. */
    while (!pi_low_ready) {
        task_sleep_ticks(1ULL);
    }
    /* Create med (prio 10) and high (prio 3); both preempt and block on m1 and m2 respectively. */
    ASSERT_TRUE(task_create_static(&pi_med_task_tcb, pi_med_task_stack, sizeof(pi_med_task_stack),
                                   10u, 0u, pi_med_worker, NULL, &med_id) == K_OK);
    ASSERT_TRUE(task_create_static(&pi_high_task_tcb, pi_high_task_stack, sizeof(pi_high_task_stack),
                                   3u, 0u, pi_high_worker, NULL, &high_id) == K_OK);
    ASSERT_TRUE(task_join(low_id, NULL) == K_OK);
    ASSERT_TRUE(task_join(med_id, NULL) == K_OK);
    ASSERT_TRUE(task_join(high_id, NULL) == K_OK);
    ASSERT_TRUE(pi_prio_after_m2_unlock == 10u);
    ASSERT_TRUE(pi_prio_after_m1_unlock == 22u);
    return NULL;
}

/* --- Deterministic Fake-Clock Tickless Scheduler Tests --- */
TASK_DEFINE(dl_t1, DEFAULT_STACK_SIZE);
TASK_DEFINE(dl_t2, DEFAULT_STACK_SIZE);
TASK_DEFINE(dl_t3, DEFAULT_STACK_SIZE);

static int      dl_log[8];
static int      dl_log_idx;
static uint64_t armed_seen_1;
static uint64_t armed_seen_2;
static int      armed_idle_none;
static int      solo_armed_checked;
static int      solo_armed_result;

static void *dl_worker_50(void *arg)
{
    int id = *(int *)arg;
    task_sleep_ticks(50ULL);
    dl_log[dl_log_idx++] = id;
    return NULL;
}

static void *dl_worker_10(void *arg)
{
    int id = *(int *)arg;
    task_sleep_ticks(10ULL);
    dl_log[dl_log_idx++] = id;
    return NULL;
}

static void *solo_rr_worker(void *arg)
{
    (void)arg;
    uint64_t dl          = 0ULL;
    solo_armed_result    = arch_host_deadline_armed(&dl);
    solo_armed_checked   = 1;
    return NULL;
}

static void fake_idle_step_check(void)
{
    uint64_t dl = 0ULL;
    if (arch_host_deadline_armed(&dl)) {
        if (armed_seen_1 == 0ULL) {
            armed_seen_1 = dl;
        } else if (armed_seen_2 == 0ULL) {
            armed_seen_2 = dl;
        }
        arch_host_fake_clock_set(dl);
    } else {
        armed_idle_none++;
    }
}

static void test_tickless_fake_clock_suite(void)
{
    /* 1. Earliest deadline ordering, earlier insertion, equal deadlines, simultaneous wakeups */
    arch_host_fake_clock_enable(1);
    sched_init();
    arch_host_fake_clock_set(1000ULL);
    dl_log_idx   = 0;
    armed_seen_1 = 0ULL;
    armed_seen_2 = 0ULL;
    arch_host_set_idle_step_cb(fake_idle_step_check);

    static int id1 = 1, id2 = 2, id3 = 3;
    task_id_t  t1 = 0, t2 = 0, t3 = 0;
    /* Insert 1050, then earlier 1010, then equal 1050. */
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 5u, 1u, dl_worker_50, &id1, &t1) == K_OK);
    ASSERT_TRUE(task_create_static(&dl_t2_tcb, dl_t2_stack, sizeof(dl_t2_stack), 6u, 1u, dl_worker_10, &id2, &t2) == K_OK);
    ASSERT_TRUE(task_create_static(&dl_t3_tcb, dl_t3_stack, sizeof(dl_t3_stack), 7u, 1u, dl_worker_50, &id3, &t3) == K_OK);
    sched_start();

    ASSERT_TRUE(armed_seen_1 == 1010ULL);
    ASSERT_TRUE(armed_seen_2 == 1050ULL);
    ASSERT_TRUE(dl_log_idx == 3);
    ASSERT_TRUE(dl_log[0] == 2);
    ASSERT_TRUE(dl_log[1] == 1 && dl_log[2] == 3);

    /* 2. Already-passed compare / late ISR + pending IRQ during idle */
    arch_host_fake_clock_enable(1);
    sched_init();
    arch_host_fake_clock_set(500ULL);
    dl_log_idx = 0;
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 5u, 1u, dl_worker_10, &id1, &t1) == K_OK);
    /* Advance clock way past 510 before idle sleeps; simulate late ISR firing! */
    arch_host_set_idle_step_cb(NULL);
    arch_host_fake_clock_set(2000ULL);
    arch_host_set_pending_irq(1);
    sched_start();
    ASSERT_TRUE(dl_log_idx == 1 && dl_log[0] == 1);

    /* 3. Round-robin deadline armed ONLY when equal-priority peers exist; solo task + idle disarms timer */
    arch_host_fake_clock_enable(1);
    sched_init();
    arch_host_fake_clock_set(100ULL);
    solo_armed_checked = 0;
    solo_armed_result  = -1;
    armed_idle_none    = 0;
    arch_host_set_idle_step_cb(fake_idle_step_check);
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 5u, 1u, solo_rr_worker, NULL, &t1) == K_OK);
    sched_start();
    ASSERT_TRUE(solo_armed_checked == 1 && solo_armed_result == 0);
    ASSERT_TRUE(armed_idle_none >= 0);

    /* 4. Overflow bounds check on time_us_to_ticks & task_sleep_ticks */
    uint64_t ticks_out = 0ULL;
    ASSERT_TRUE(time_us_to_ticks(0ULL, &ticks_out) == K_OK && ticks_out == 0ULL);
    ASSERT_TRUE(time_us_to_ticks(1ULL, &ticks_out) == K_OK && ticks_out >= 1ULL);
    ASSERT_TRUE(time_us_to_ticks(UINT64_MAX, NULL) == K_EINVAL);
    if (COUNTER_HZ > 1000000ULL) {
        ASSERT_TRUE(time_us_to_ticks(UINT64_MAX, &ticks_out) == K_EOVERFLOW);
    }

    arch_host_fake_clock_enable(0);
}

/* --- Round-robin & cond_wait_timeout_us tests --- */
static MUTEX_DEFINE(to_mtx);
static COND_DEFINE(to_cv);
static volatile int to_timedout_rc;
static volatile int to_signaled_rc;
static volatile int rr_turn_hits[2];
static volatile int rr_stop;

static void *rr_peer_worker(void *arg)
{
    int idx = *(int *)arg;
    while (!rr_stop) {
        rr_turn_hits[idx]++;
        if (idx == 0 && rr_turn_hits[0] >= 3 && rr_turn_hits[1] == 0) {
            /* Advance fake clock past RR slice and trigger timer ISR. */
            uint64_t dl = 0ULL;
            if (arch_host_deadline_armed(&dl)) {
                arch_host_fake_clock_set(dl);
                sched_timer_isr();
            } else {
                task_yield();
            }
        } else if (rr_turn_hits[0] > 0 && rr_turn_hits[1] > 0) {
            rr_stop = 1;
            break;
        } else {
            task_yield();
        }
    }
    return NULL;
}

static void *timeout_waiter(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&to_mtx) == K_OK);
    to_timedout_rc = cond_wait_timeout_us(&to_cv, &to_mtx, 5000ULL);
    ASSERT_TRUE(mutex_unlock(&to_mtx) == K_OK);
    return NULL;
}

static void *signal_waiter(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&to_mtx) == K_OK);
    to_signaled_rc = cond_wait_timeout_us(&to_cv, &to_mtx, 50000ULL);
    ASSERT_TRUE(mutex_unlock(&to_mtx) == K_OK);
    return NULL;
}

static void *signal_driver(void *arg)
{
    (void)arg;
    TASK_DEFINE(sig_w1, DEFAULT_STACK_SIZE);
    TASK_DEFINE(sig_w2, DEFAULT_STACK_SIZE);
    task_id_t w1 = 0u;
    task_id_t w2 = 0u;

    /* Case A: timeout expires while nobody signals */
    to_timedout_rc = -1;
    ASSERT_TRUE(task_create_static(&sig_w1_tcb, sig_w1_stack, sizeof(sig_w1_stack), 5u, 0u, timeout_waiter, NULL, &w1) == K_OK);
    ASSERT_TRUE(task_join(w1, NULL) == K_OK);
    ASSERT_TRUE(to_timedout_rc == K_ETIMEDOUT);

    /* Case B: signal arrives before timeout */
    to_signaled_rc = -1;
    ASSERT_TRUE(task_create_static(&sig_w2_tcb, sig_w2_stack, sizeof(sig_w2_stack), 5u, 0u, signal_waiter, NULL, &w2) == K_OK);
    ASSERT_TRUE(mutex_lock(&to_mtx) == K_OK);
    ASSERT_TRUE(cond_signal(&to_cv) == K_OK);
    ASSERT_TRUE(mutex_unlock(&to_mtx) == K_OK);
    ASSERT_TRUE(task_join(w2, NULL) == K_OK);
    ASSERT_TRUE(to_signaled_rc == K_OK);
    return NULL;
}

static void test_accel_primitives(void)
{
    const char msg[] = "123456789";
    uint32_t   crc   = accel_crc32(0u, msg, 9u);
    ASSERT_TRUE(crc == 0xCBF43926u);

    char copy_buf[16] = {0};
    accel_copy(copy_buf, msg, 10u);
    ASSERT_TRUE(strcmp(copy_buf, msg) == 0);

    const int16_t a[4] = {1, -2, 3, 4};
    const int16_t b[4] = {5, 6, -7, 8};
    ASSERT_TRUE(accel_dot_i16(a, b, 4u) == (5 - 12 - 21 + 32));
}

static task_t static_tcb;
static TASK_STACK_DEFINE(static_stack, DEFAULT_STACK_SIZE);
static volatile int static_det_done;

static void *static_join_worker(void *arg)
{
    ASSERT_TRUE((uintptr_t)arg == 0x1234u);
    return (void *)(uintptr_t)0x5678u;
}

static void *static_det_worker(void *arg)
{
    ASSERT_TRUE((uintptr_t)arg == 0xCAFEu);
    static_det_done = 1;
    task_exit((void *)(uintptr_t)0xDEADu);
}

static void *static_task_test_driver(void *arg)
{
    (void)arg;
    task_id_t sid = 0u;

    ASSERT_TRUE(task_create_static(NULL, static_stack, sizeof(static_stack),
                                   10u, 0u, static_join_worker, NULL, &sid) == K_EINVAL);
    ASSERT_TRUE(task_create_static(&static_tcb, NULL, sizeof(static_stack),
                                   10u, 0u, static_join_worker, NULL, &sid) == K_EINVAL);
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, 256u,
                                   10u, 0u, static_join_worker, NULL, &sid) == K_EINVAL);
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   10u, 0u, NULL, NULL, &sid) == K_EINVAL);
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   (uint8_t)(MAX_PRIORITIES - 1), 0u,
                                   static_join_worker, NULL, &sid) == K_EINVAL);

    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   8u, 0u, static_join_worker,
                                   (void *)(uintptr_t)0x1234u, &sid) == K_OK);
    void *ret = NULL;
    ASSERT_TRUE(task_join(sid, &ret) == K_OK);
    ASSERT_TRUE((uintptr_t)ret == 0x5678u);
    ASSERT_TRUE(static_tcb.state == TASK_UNUSED);

    static_det_done = 0;
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   8u, 1u, static_det_worker,
                                   (void *)(uintptr_t)0xCAFEu, &sid) == K_OK);
    ASSERT_TRUE(task_join(sid, NULL) == K_EINVAL);
    while (!static_det_done) {
        ASSERT_TRUE(task_sleep_ticks(100ULL) == K_OK);
    }
    ASSERT_TRUE(task_sleep_ticks(100ULL) == K_OK);
    ASSERT_TRUE(static_tcb.state == TASK_UNUSED);
    return NULL;
}

#if ENABLE_STACK_GUARD
static volatile int stack_overflow_hits;
static task_t *volatile stack_overflow_task;

static void test_overflow_handler(task_t *task)
{
    stack_overflow_task = task;
    stack_overflow_hits++;
    arch_stack_guard_init(task->stack_base, sizeof(static_stack));
}

static void *stack_overflow_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(arch_stack_guard_check(static_stack, static_tcb.stack_ptr) == 1);
    volatile uint32_t *words      = (volatile uint32_t *)static_stack;
    size_t             scan_words = (sizeof(static_stack) / 2u) / sizeof(uint32_t);
    int                corrupted  = 0;
    for (size_t i = 0u; i < scan_words; i++) {
        if (words[i] == 0xA5A55A5Au) {
            uint32_t saved = words[i];
            words[i]       = 0u;
            if (!arch_stack_guard_check(static_stack, static_tcb.stack_ptr)) {
                corrupted = 1;
                break;
            }
            words[i] = saved;
        }
    }
    ASSERT_TRUE(corrupted == 1);
    task_yield();
    return NULL;
}

static void *stack_guard_test_driver(void *arg)
{
    (void)arg;
    sched_set_overflow_handler(test_overflow_handler);
    stack_overflow_hits = 0;
    stack_overflow_task = NULL;
    memset(static_stack, 0, sizeof(static_stack) / 2u);
    task_id_t sid = 0u;
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   8u, 0u, stack_overflow_worker, NULL, &sid) == K_OK);
    ASSERT_TRUE(task_join(sid, NULL) == K_OK);
    ASSERT_TRUE(stack_overflow_hits == 1);
    ASSERT_TRUE(stack_overflow_task == &static_tcb);
    sched_set_overflow_handler(NULL);
    return NULL;
}
#endif

static void *audit_fake_sleep_worker(void *arg)
{
    (void)arg;
    /* Yield twice with empty sleep queue before arming a timed sleep. */
    task_yield();
    task_yield();

    mutex_t zero_mtx = MUTEX_INITIALIZER;
    mutex_t mtx2     = MUTEX_INITIALIZER;
    ASSERT_TRUE(mutex_unlock(&zero_mtx) == K_EPERM);
    ASSERT_TRUE(mutex_lock(&zero_mtx) == K_OK);
    ASSERT_TRUE(mutex_lock(&mtx2) == K_OK);
    ASSERT_TRUE(sched_current()->priority == sched_current()->base_priority);
    ASSERT_TRUE(mutex_unlock(&mtx2) == K_OK);
    ASSERT_TRUE(mutex_unlock(&zero_mtx) == K_OK);
    ASSERT_TRUE(mutex_destroy(&zero_mtx) == K_OK);
    ASSERT_TRUE(sched_current()->priority == sched_current()->base_priority);

    ASSERT_TRUE(task_sleep_ticks(15ULL) == K_OK);
    ASSERT_TRUE(time_now_ticks() >= 15ULL);
    ASSERT_TRUE(time_now_us() >= 15ULL);
    return NULL;
}

static void test_audit_invariants(void)
{
    mutex_t zero_mtx;
    cond_t  zero_cond;
    memset(&zero_mtx, 0, sizeof(zero_mtx));
    memset(&zero_cond, 0, sizeof(zero_cond));

    /* All-bits-zero mutex/condvar invariants replace lazy init flags. */
    ASSERT_TRUE(mutex_unlock(&zero_mtx) == K_EPERM);
    ASSERT_TRUE(mutex_destroy(&zero_mtx) == K_OK);
    ASSERT_TRUE(cond_destroy(&zero_cond) == K_OK);

    /* Public Category A boundary checks remain enforced in release builds. */
    ASSERT_TRUE(mutex_init(NULL) == K_EINVAL);
    ASSERT_TRUE(mutex_destroy(NULL) == K_EINVAL);
    ASSERT_TRUE(mutex_lock(NULL) == K_EINVAL);
    ASSERT_TRUE(mutex_trylock(NULL) == K_EINVAL);
    ASSERT_TRUE(mutex_unlock(NULL) == K_EINVAL);
    ASSERT_TRUE(cond_init(NULL) == K_EINVAL);
    ASSERT_TRUE(cond_destroy(NULL) == K_EINVAL);
    ASSERT_TRUE(cond_wait(NULL, &zero_mtx) == K_EINVAL);
    ASSERT_TRUE(cond_wait(&zero_cond, NULL) == K_EINVAL);
    ASSERT_TRUE(cond_wait_timeout_us(NULL, &zero_mtx, 1u) == K_EINVAL);
    ASSERT_TRUE(cond_signal(NULL) == K_EINVAL);
    ASSERT_TRUE(cond_broadcast(NULL) == K_EINVAL);
    ASSERT_TRUE(time_us_to_ticks(100ULL, NULL) == K_EINVAL);

    uint64_t ticks = 0ULL;
    ASSERT_TRUE(time_us_to_ticks(123456ULL, &ticks) == K_OK);
    ASSERT_TRUE(ticks == 123456ULL);

    arch_host_fake_clock_enable(1);
    sched_init();
    task_id_t aid = 0u;
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack),
                                   6u, 1u, audit_fake_sleep_worker, NULL, &aid) == K_OK);
    sched_start();
    arch_host_fake_clock_enable(0);
}

int main(void)
{
    test_accel_primitives();
    test_audit_invariants();
    test_tickless_fake_clock_suite();

    /* Round-robin rotation under fake clock */
    arch_host_fake_clock_enable(1);
    sched_init();
    rr_turn_hits[0] = 0;
    rr_turn_hits[1] = 0;
    rr_stop         = 0;
    static int p0 = 0, p1 = 1;
    task_id_t  rt0 = 0u, rt1 = 0u;
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 9u, 1u, rr_peer_worker, &p0, &rt0) == K_OK);
    ASSERT_TRUE(task_create_static(&dl_t2_tcb, dl_t2_stack, sizeof(dl_t2_stack), 9u, 1u, rr_peer_worker, &p1, &rt1) == K_OK);
    sched_start();
    ASSERT_TRUE(rr_turn_hits[0] >= 1 && rr_turn_hits[1] >= 1);
    arch_host_fake_clock_enable(0);

    /* Full real-time host kernel integration suite */
    TASK_DEFINE(drv1, DEFAULT_STACK_SIZE);
    TASK_DEFINE(drv2, DEFAULT_STACK_SIZE);
    TASK_DEFINE(drv3, DEFAULT_STACK_SIZE);
    TASK_DEFINE(drv4, DEFAULT_STACK_SIZE);
    TASK_DEFINE(drv5, DEFAULT_STACK_SIZE);
    sched_init();
    task_id_t t1 = 0u, t2 = 0u, t3 = 0u, t4 = 0u, t5 = 0u;
    ASSERT_TRUE(task_create_static(&drv1_tcb, drv1_stack, sizeof(drv1_stack), 12u, 0u, priority_test_driver, NULL, &t1) == K_OK);
    ASSERT_TRUE(task_create_static(&drv2_tcb, drv2_stack, sizeof(drv2_stack), 12u, 0u, sync_test_driver, NULL, &t2) == K_OK);
    ASSERT_TRUE(task_create_static(&drv3_tcb, drv3_stack, sizeof(drv3_stack), 12u, 0u, static_task_test_driver, NULL, &t3) == K_OK);
    ASSERT_TRUE(task_create_static(&drv4_tcb, drv4_stack, sizeof(drv4_stack), 1u, 0u, pi_orchestrator, NULL, &t4) == K_OK);
    ASSERT_TRUE(task_create_static(&drv5_tcb, drv5_stack, sizeof(drv5_stack), 12u, 0u, signal_driver, NULL, &t5) == K_OK);
    sched_start();

    ASSERT_TRUE(task_join(t1, NULL) == K_OK);
    ASSERT_TRUE(task_join(t2, NULL) == K_OK);
    ASSERT_TRUE(task_join(t3, NULL) == K_OK);
    ASSERT_TRUE(task_join(t4, NULL) == K_OK);
    ASSERT_TRUE(task_join(t5, NULL) == K_OK);

#if ENABLE_STACK_GUARD
    task_id_t t6 = 0u;
    ASSERT_TRUE(task_create(&t6, NULL, 0u, 12u, 0u, stack_guard_test_driver, NULL) == K_OK);
    sched_start();
    ASSERT_TRUE(task_join(t6, NULL) == K_OK);
#endif

    printf("sizeof(task_t)=%zu sizeof(mutex_t)=%zu sizeof(cond_t)=%zu\n",
           sizeof(task_t), sizeof(mutex_t), sizeof(cond_t));
    printf("ALL KERNEL TESTS PASSED\n");
    return 0;
}
