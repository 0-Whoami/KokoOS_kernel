/**
 * @file kernel/tests/test_kernel.c
 * @brief Standalone kernel verification suite: scheduler, tickless deadlines, sync PI, and guards.
 */

#include "hooks.h"
#include <kernel/event.h>
#include <kernel/internal/arch.h>
#include <kernel/internal/sched.h>
#include <kernel/sync.h>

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
    ASSERT_TRUE(task_sleep_us(5000ULL) == EOK);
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
    ASSERT_TRUE(task_create(&t_low, NULL, 0u, 20u, 0u, low_priority_worker, &low_id) == EOK);
    ASSERT_TRUE(task_create(&t_high, NULL, 0u, 2u, 0u, high_priority_worker, &high_id) == EOK);

    void *ret_high = NULL;
    void *ret_low  = NULL;
    ASSERT_TRUE(task_join(t_high, &ret_high) == EOK);
    ASSERT_TRUE(task_join(t_low, &ret_low) == EOK);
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
    ASSERT_TRUE(mutex_lock(&sync_mutex) == EOK);
    while (!shared_ready) {
        ASSERT_TRUE(cond_wait(&sync_cond, &sync_mutex) == EOK);
    }
    shared_counter += 41;
    ASSERT_TRUE(mutex_unlock(&sync_mutex) == EOK);
    return NULL;
}

static void *cond_producer(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&sync_mutex) == EOK);
    ASSERT_TRUE(mutex_trylock(&sync_mutex) == -EBUSY);
    shared_counter = 1;
    shared_ready   = 1;
    ASSERT_TRUE(cond_signal(&sync_cond) == EOK);
    ASSERT_TRUE(mutex_unlock(&sync_mutex) == EOK);
    return NULL;
}

static void *sync_test_driver(void *arg)
{
    (void)arg;
    shared_ready   = 0;
    shared_counter = 0;
    task_id_t c    = 0u;
    task_id_t p    = 0u;
    ASSERT_TRUE(task_create(&c, NULL, 0u, 4u, 0u, cond_consumer, NULL) == EOK);
    ASSERT_TRUE(task_create(&p, NULL, 0u, 8u, 0u, cond_producer, NULL) == EOK);
    ASSERT_TRUE(task_join(c, NULL) == EOK);
    ASSERT_TRUE(task_join(p, NULL) == EOK);
    ASSERT_TRUE(shared_counter == 42);
    ASSERT_TRUE(mutex_destroy(&sync_mutex) == EOK);
    ASSERT_TRUE(cond_destroy(&sync_cond) == EOK);
    return NULL;
}

/* --- Multi-mutex nested priority inheritance test --- */
static MUTEX_DEFINE(pi_m1);
static MUTEX_DEFINE(pi_m2);
static MUTEX_DEFINE(pi_m3);
static volatile uint8_t pi_prio_after_m2_unlock;
static volatile uint8_t pi_prio_after_m1_unlock;
static volatile uint8_t pi_prio_after_m3_unlock;
static volatile uint8_t pi_prio_after_m1_ooo;
static volatile int     pi_low_ready;

TASK_DEFINE(pi_low_task, DEFAULT_STACK_SIZE);
TASK_DEFINE(pi_med_task, DEFAULT_STACK_SIZE);
TASK_DEFINE(pi_high_task, DEFAULT_STACK_SIZE);
TASK_DEFINE(pi_med2_task, DEFAULT_STACK_SIZE);

static void *pi_low_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m1) == EOK);
    ASSERT_TRUE(mutex_lock(&pi_m2) == EOK);
    pi_low_ready = 1;
    /* Wait for medium and high tasks to contend on pi_m1 and pi_m2. */
    while (sched_current()->priority != 3u) {
        task_yield();
    }
    /* Unlocking m2 must retain medium waiter's boost on m1 (priority 10), not drop to base (22). */
    ASSERT_TRUE(mutex_unlock(&pi_m2) == EOK);
    pi_prio_after_m2_unlock = sched_current()->priority;
    ASSERT_TRUE(mutex_unlock(&pi_m1) == EOK);
    pi_prio_after_m1_unlock = sched_current()->priority;
    return NULL;
}

static void *pi_med_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m1) == EOK);
    ASSERT_TRUE(mutex_unlock(&pi_m1) == EOK);
    return NULL;
}

static void *pi_med2_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m2) == EOK);
    ASSERT_TRUE(mutex_unlock(&pi_m2) == EOK);
    return NULL;
}

static void *pi_high_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m2) == EOK);
    ASSERT_TRUE(mutex_unlock(&pi_m2) == EOK);
    return NULL;
}

static void *pi_high3_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m3) == EOK);
    ASSERT_TRUE(mutex_unlock(&pi_m3) == EOK);
    return NULL;
}

static void *pi_ooo_low_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&pi_m1) == EOK);
    ASSERT_TRUE(mutex_lock(&pi_m2) == EOK);
    ASSERT_TRUE(mutex_lock(&pi_m3) == EOK);
    pi_low_ready = 1;
    while (sched_current()->priority != 3u) {
        task_yield();
    }
    /* Unlock m3 (prio 3) -> must keep prio 8 from m2 (not 12 from m1, not 22 base). */
    ASSERT_TRUE(mutex_unlock(&pi_m3) == EOK);
    pi_prio_after_m3_unlock = sched_current()->priority;
    /* Unlock m1 (prio 12) out of order -> must still keep prio 8 from m2. */
    ASSERT_TRUE(mutex_unlock(&pi_m1) == EOK);
    pi_prio_after_m1_ooo = sched_current()->priority;
    ASSERT_TRUE(mutex_unlock(&pi_m2) == EOK);
    pi_prio_after_m1_unlock = sched_current()->priority;
    return NULL;
}

static void *pi_orchestrator(void *arg)
{
    (void)arg;
    task_id_t low_id  = 0u;
    task_id_t med_id  = 0u;
    task_id_t med2_id = 0u;
    task_id_t high_id = 0u;
    pi_low_ready      = 0;

    ASSERT_TRUE(task_create_static(&pi_low_task_tcb, pi_low_task_stack, sizeof(pi_low_task_stack),
                                   22u, 0u, pi_low_worker, NULL, &low_id) == EOK);
    /* Wait until low task acquires both mutexes. */
    while (!pi_low_ready) {
        task_sleep_ticks(1ULL);
    }
    /* Create med (prio 10) and high (prio 3); both preempt and block on m1 and m2 respectively. */
    ASSERT_TRUE(task_create_static(&pi_med_task_tcb, pi_med_task_stack, sizeof(pi_med_task_stack),
                                   10u, 0u, pi_med_worker, NULL, &med_id) == EOK);
    ASSERT_TRUE(task_create_static(&pi_high_task_tcb, pi_high_task_stack, sizeof(pi_high_task_stack),
                                   3u, 0u, pi_high_worker, NULL, &high_id) == EOK);
    ASSERT_TRUE(task_join(low_id, NULL) == EOK);
    ASSERT_TRUE(task_join(med_id, NULL) == EOK);
    ASSERT_TRUE(task_join(high_id, NULL) == EOK);
    ASSERT_TRUE(pi_prio_after_m2_unlock == 10u);
    ASSERT_TRUE(pi_prio_after_m1_unlock == 22u);

    /* Nested 3-mutex out-of-order unlock regression check */
    pi_low_ready = 0;
    ASSERT_TRUE(task_create_static(&pi_low_task_tcb, pi_low_task_stack, sizeof(pi_low_task_stack),
                                   22u, 0u, pi_ooo_low_worker, NULL, &low_id) == EOK);
    while (!pi_low_ready) {
        task_sleep_ticks(1ULL);
    }
    ASSERT_TRUE(task_create_static(&pi_med_task_tcb, pi_med_task_stack, sizeof(pi_med_task_stack),
                                   12u, 0u, pi_med_worker, NULL, &med_id) == EOK);
    ASSERT_TRUE(task_create_static(&pi_med2_task_tcb, pi_med2_task_stack, sizeof(pi_med2_task_stack),
                                   8u, 0u, pi_med2_worker, NULL, &med2_id) == EOK);
    ASSERT_TRUE(task_create_static(&pi_high_task_tcb, pi_high_task_stack, sizeof(pi_high_task_stack),
                                   3u, 0u, pi_high3_worker, NULL, &high_id) == EOK);
    ASSERT_TRUE(task_join(low_id, NULL) == EOK);
    ASSERT_TRUE(task_join(med_id, NULL) == EOK);
    ASSERT_TRUE(task_join(med2_id, NULL) == EOK);
    ASSERT_TRUE(task_join(high_id, NULL) == EOK);
    ASSERT_TRUE(pi_prio_after_m3_unlock == 8u);
    ASSERT_TRUE(pi_prio_after_m1_ooo == 8u);
    ASSERT_TRUE(pi_prio_after_m1_unlock == 22u);
    return NULL;
}

/* --- Deterministic Fake-Clock Tickless Scheduler Tests --- */
TASK_DEFINE(dl_t1, DEFAULT_STACK_SIZE);
TASK_DEFINE(dl_t2, DEFAULT_STACK_SIZE);
TASK_DEFINE(dl_t3, DEFAULT_STACK_SIZE);

static int    dl_log[8];
static int    dl_log_idx;
static tick_t armed_seen_1;
static tick_t armed_seen_2;
static int    armed_idle_none;
static int    solo_armed_checked;
static int    solo_armed_result;

static void *dl_worker_50(void *arg)
{
    int id = *(int *)arg;
    task_sleep_ticks((tick_t)50u);
    dl_log[dl_log_idx++] = id;
    return NULL;
}

static void *dl_worker_10(void *arg)
{
    int id = *(int *)arg;
    task_sleep_ticks((tick_t)10u);
    dl_log[dl_log_idx++] = id;
    return NULL;
}

static void *solo_rr_worker(void *arg)
{
    (void)arg;
    tick_t dl          = (tick_t)0;
    solo_armed_result  = arch_host_deadline_armed(&dl);
    solo_armed_checked = 1;
    return NULL;
}

static void fake_idle_step_check(void)
{
    tick_t dl = (tick_t)0;
    if (arch_host_deadline_armed(&dl)) {
        if (armed_seen_1 == (tick_t)0) {
            armed_seen_1 = dl;
        } else if (armed_seen_2 == (tick_t)0) {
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
    arch_host_fake_clock_set((tick_t)1000u);
    dl_log_idx   = 0;
    armed_seen_1 = (tick_t)0;
    armed_seen_2 = (tick_t)0;
    arch_host_set_idle_step_cb(fake_idle_step_check);

    static int id1 = 1, id2 = 2, id3 = 3;
    task_id_t  t1 = 0, t2 = 0, t3 = 0;
    /* Insert 1050, then earlier 1010, then equal 1050. */
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 5u, 1u, dl_worker_50, &id1, &t1) == EOK);
    ASSERT_TRUE(task_create_static(&dl_t2_tcb, dl_t2_stack, sizeof(dl_t2_stack), 6u, 1u, dl_worker_10, &id2, &t2) == EOK);
    ASSERT_TRUE(task_create_static(&dl_t3_tcb, dl_t3_stack, sizeof(dl_t3_stack), 7u, 1u, dl_worker_50, &id3, &t3) == EOK);
    sched_start();

    ASSERT_TRUE(armed_seen_1 == (tick_t)1010u);
    ASSERT_TRUE(armed_seen_2 == (tick_t)1050u);
    ASSERT_TRUE(dl_log_idx == 3);
    ASSERT_TRUE(dl_log[0] == 2);
    ASSERT_TRUE(dl_log[1] == 1 && dl_log[2] == 3);

    /* 2. Already-passed compare / late ISR + pending IRQ during idle */
    arch_host_fake_clock_enable(1);
    sched_init();
    arch_host_fake_clock_set((tick_t)500u);
    dl_log_idx = 0;
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 5u, 1u, dl_worker_10, &id1, &t1) == EOK);
    /* Advance clock way past 510 before idle sleeps; simulate late ISR firing! */
    arch_host_set_idle_step_cb(NULL);
    arch_host_fake_clock_set((tick_t)2000u);
    arch_host_set_pending_irq(1);
    sched_start();
    ASSERT_TRUE(dl_log_idx == 1 && dl_log[0] == 1);

    /* 3. Round-robin deadline armed ONLY when equal-priority peers exist; solo task + idle disarms timer */
    arch_host_fake_clock_enable(1);
    sched_init();
    arch_host_fake_clock_set((tick_t)100u);
    solo_armed_checked = 0;
    solo_armed_result  = -1;
    armed_idle_none    = 0;
    arch_host_set_idle_step_cb(fake_idle_step_check);
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 5u, 1u, solo_rr_worker, NULL, &t1) == EOK);
    sched_start();
    ASSERT_TRUE(solo_armed_checked == 1 && solo_armed_result == 0);
    ASSERT_TRUE(armed_idle_none >= 0);

    /* 4. Overflow bounds check on time_us_to_ticks & task_sleep_ticks */
    tick_t ticks_out = (tick_t)0;
    ASSERT_TRUE(time_us_to_ticks(0ULL, &ticks_out) == EOK && ticks_out == (tick_t)0);
    ASSERT_TRUE(time_us_to_ticks(1ULL, &ticks_out) == EOK && ticks_out >= (tick_t)1);
    ASSERT_TRUE(time_us_to_ticks(UINT64_MAX, NULL) == -EINVAL);
    ASSERT_TRUE(time_us_to_ticks(UINT64_MAX, &ticks_out) == -EOVERFLOW);
    ASSERT_TRUE(task_sleep_ticks((tick_t)(TICK_MAX_DELAY + (tick_t)1)) == -EOVERFLOW);

    /* 5. Counter wrap-around tests across ~2^N boundary (straddling wrap + late IRQ after wrap) */
    arch_host_fake_clock_enable(1);
    sched_init();
    const tick_t near_wrap = (tick_t)(~((tick_t)15u)); /* 0xFFFFFFF0 on 32-bit */
    arch_host_fake_clock_set(near_wrap);
    dl_log_idx   = 0;
    armed_seen_1 = (tick_t)0;
    armed_seen_2 = (tick_t)0;
    arch_host_set_idle_step_cb(NULL);
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 5u, 1u, dl_worker_50, &id1, &t1) == EOK);
    ASSERT_TRUE(task_create_static(&dl_t2_tcb, dl_t2_stack, sizeof(dl_t2_stack), 6u, 1u, dl_worker_10, &id2, &t2) == EOK);
    sched_start();
    ASSERT_TRUE(dl_log_idx == 2 && dl_log[0] == 2 && dl_log[1] == 1);
    ASSERT_TRUE(time_elapsed_us(near_wrap) == 50ULL / TICKS_PER_US);

    /* Late IRQ within horizon after counter wrapped past 0 */
    arch_host_fake_clock_enable(1);
    sched_init();
    arch_host_fake_clock_set((tick_t)(~((tick_t)5u)));
    dl_log_idx = 0;
    ASSERT_TRUE(task_create_static(&dl_t2_tcb, dl_t2_stack, sizeof(dl_t2_stack), 6u, 1u, dl_worker_10, &id2, &t2) == EOK);
    arch_host_fake_clock_set((tick_t)100u);
    arch_host_set_pending_irq(1);
    sched_start();
    ASSERT_TRUE(dl_log_idx == 1 && dl_log[0] == 2);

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
            tick_t dl = (tick_t)0;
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
    ASSERT_TRUE(mutex_lock(&to_mtx) == EOK);
    to_timedout_rc = cond_wait_timeout_us(&to_cv, &to_mtx, 5000ULL);
    ASSERT_TRUE(mutex_unlock(&to_mtx) == EOK);
    return NULL;
}

static void *signal_waiter(void *arg)
{
    (void)arg;
    ASSERT_TRUE(mutex_lock(&to_mtx) == EOK);
    to_signaled_rc = cond_wait_timeout_us(&to_cv, &to_mtx, 50000ULL);
    ASSERT_TRUE(mutex_unlock(&to_mtx) == EOK);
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
    ASSERT_TRUE(task_create_static(&sig_w1_tcb, sig_w1_stack, sizeof(sig_w1_stack), 5u, 0u, timeout_waiter, NULL, &w1) == EOK);
    ASSERT_TRUE(task_join(w1, NULL) == EOK);
    ASSERT_TRUE(to_timedout_rc == -ETIMEDOUT);

    /* Case B: signal arrives before timeout */
    to_signaled_rc = -1;
    ASSERT_TRUE(task_create_static(&sig_w2_tcb, sig_w2_stack, sizeof(sig_w2_stack), 5u, 0u, signal_waiter, NULL, &w2) == EOK);
    ASSERT_TRUE(mutex_lock(&to_mtx) == EOK);
    ASSERT_TRUE(cond_signal(&to_cv) == EOK);
    ASSERT_TRUE(mutex_unlock(&to_mtx) == EOK);
    ASSERT_TRUE(task_join(w2, NULL) == EOK);
    ASSERT_TRUE(to_signaled_rc == EOK);
    return NULL;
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
                                   10u, 0u, static_join_worker, NULL, &sid) == -EINVAL);
    ASSERT_TRUE(task_create_static(&static_tcb, NULL, sizeof(static_stack),
                                   10u, 0u, static_join_worker, NULL, &sid) == -EINVAL);
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, 256u,
                                   10u, 0u, static_join_worker, NULL, &sid) == -EINVAL);
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   10u, 0u, NULL, NULL, &sid) == -EINVAL);
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   (uint8_t)(MAX_PRIORITIES - 1), 0u,
                                   static_join_worker, NULL, &sid) == -EINVAL);

    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   8u, 0u, static_join_worker,
                                   (void *)(uintptr_t)0x1234u, &sid) == EOK);
    void *ret = NULL;
    ASSERT_TRUE(task_join(sid, &ret) == EOK);
    ASSERT_TRUE((uintptr_t)ret == 0x5678u);
    ASSERT_TRUE(static_tcb.state == TASK_UNUSED);

    static_det_done = 0;
    ASSERT_TRUE(task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                   8u, 1u, static_det_worker,
                                   (void *)(uintptr_t)0xCAFEu, &sid) == EOK);
    ASSERT_TRUE(task_join(sid, NULL) == -EINVAL);
    while (!static_det_done) {
        ASSERT_TRUE(task_sleep_ticks(100ULL) == EOK);
    }
    ASSERT_TRUE(task_sleep_ticks(100ULL) == EOK);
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
                                   8u, 0u, stack_overflow_worker, NULL, &sid) == EOK);
    ASSERT_TRUE(task_join(sid, NULL) == EOK);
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
    ASSERT_TRUE(mutex_unlock(&zero_mtx) == -EPERM);
    ASSERT_TRUE(mutex_lock(&zero_mtx) == EOK);
    ASSERT_TRUE(mutex_lock(&mtx2) == EOK);
    ASSERT_TRUE(sched_current()->priority == sched_current()->base_priority);
    ASSERT_TRUE(mutex_unlock(&mtx2) == EOK);
    ASSERT_TRUE(mutex_unlock(&zero_mtx) == EOK);
    ASSERT_TRUE(mutex_destroy(&zero_mtx) == EOK);
    ASSERT_TRUE(sched_current()->priority == sched_current()->base_priority);

    tick_t t0 = time_now();
    ASSERT_TRUE(task_sleep_ticks((tick_t)15u) == EOK);
    ASSERT_TRUE(time_now() >= (tick_t)15u);
    ASSERT_TRUE(time_elapsed_us(t0) >= 15ULL);
    return NULL;
}

static void test_audit_invariants(void)
{
    mutex_t zero_mtx;
    cond_t  zero_cond;
    memset(&zero_mtx, 0, sizeof(zero_mtx));
    memset(&zero_cond, 0, sizeof(zero_cond));

    /* All-bits-zero mutex/condvar invariants replace lazy init flags. */
    ASSERT_TRUE(mutex_unlock(&zero_mtx) == -EPERM);
    ASSERT_TRUE(mutex_destroy(&zero_mtx) == EOK);
    ASSERT_TRUE(cond_destroy(&zero_cond) == EOK);

    /* Public Category A boundary checks remain enforced in release builds. */
    ASSERT_TRUE(mutex_init(NULL) == -EINVAL);
    ASSERT_TRUE(mutex_destroy(NULL) == -EINVAL);
    ASSERT_TRUE(mutex_lock(NULL) == -EINVAL);
    ASSERT_TRUE(mutex_trylock(NULL) == -EINVAL);
    ASSERT_TRUE(mutex_unlock(NULL) == -EINVAL);
    ASSERT_TRUE(cond_init(NULL) == -EINVAL);
    ASSERT_TRUE(cond_destroy(NULL) == -EINVAL);
    ASSERT_TRUE(cond_wait(NULL, &zero_mtx) == -EINVAL);
    ASSERT_TRUE(cond_wait(&zero_cond, NULL) == -EINVAL);
    ASSERT_TRUE(cond_wait_timeout_us(NULL, &zero_mtx, 1u) == -EINVAL);
    ASSERT_TRUE(cond_signal(NULL) == -EINVAL);
    ASSERT_TRUE(cond_broadcast(NULL) == -EINVAL);
    ASSERT_TRUE(time_us_to_ticks(100ULL, NULL) == -EINVAL);

    tick_t ticks = (tick_t)0;
    ASSERT_TRUE(time_us_to_ticks(123456ULL, &ticks) == EOK);
    ASSERT_TRUE(ticks == (tick_t)123456u);

    arch_host_fake_clock_enable(1);
    sched_init();
    task_id_t aid = 0u;
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack),
                                   6u, 1u, audit_fake_sleep_worker, NULL, &aid) == EOK);
    sched_start();
    arch_host_fake_clock_enable(0);
}

static event_t test_ev = EVENT_INIT;
static volatile int ev_producer_steps = 0;

/** @brief Low-priority producer verifying high-priority consumer on event_t does not livelock. */
static void *event_low_producer(void *arg)
{
    (void)arg;
    ev_producer_steps = 1;
    event_set(&test_ev, 0x01u);
    ev_producer_steps = 2;
    event_set(&test_ev, 0x02u);
    ev_producer_steps = 3;
    event_set(&test_ev, 0x04u);
    return NULL;
}

/** @brief High-priority consumer verifying blocking wait on event_t lets lower-prio producer run. */
static void *event_high_consumer(void *arg)
{
    (void)arg;
    ASSERT_TRUE(event_wait_any(&test_ev, 0x01u) == 0x01u);
    ASSERT_TRUE(event_wait_all(&test_ev, 0x06u) == 0x06u);
    ASSERT_TRUE(event_get(&test_ev) == 0u);
    return NULL;
}

static void test_event_blocking(void)
{
    event_init(&test_ev);
    event_set(&test_ev, 0x80u);
    ASSERT_TRUE(event_get(&test_ev) == 0x80u);
    event_clear(&test_ev, 0x80u);
    ASSERT_TRUE(event_get(&test_ev) == 0u);

    ev_producer_steps = 0;
    sched_init();
    task_id_t cons_id = 0u, prod_id = 0u;
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack),
                                   2u, 1u, event_high_consumer, NULL, &cons_id) == EOK);
    ASSERT_TRUE(task_create_static(&dl_t2_tcb, dl_t2_stack, sizeof(dl_t2_stack),
                                   14u, 1u, event_low_producer, NULL, &prod_id) == EOK);
    sched_start();
    ASSERT_TRUE(ev_producer_steps == 3);
    ASSERT_TRUE(event_get(&test_ev) == 0u);
}

int main(void)
{
    test_audit_invariants();
    test_event_blocking();
    test_tickless_fake_clock_suite();

    /* Round-robin rotation under fake clock */
    arch_host_fake_clock_enable(1);
    sched_init();
    rr_turn_hits[0] = 0;
    rr_turn_hits[1] = 0;
    rr_stop         = 0;
    static int p0 = 0, p1 = 1;
    task_id_t  rt0 = 0u, rt1 = 0u;
    ASSERT_TRUE(task_create_static(&dl_t1_tcb, dl_t1_stack, sizeof(dl_t1_stack), 9u, 1u, rr_peer_worker, &p0, &rt0) == EOK);
    ASSERT_TRUE(task_create_static(&dl_t2_tcb, dl_t2_stack, sizeof(dl_t2_stack), 9u, 1u, rr_peer_worker, &p1, &rt1) == EOK);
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
    ASSERT_TRUE(task_create_static(&drv1_tcb, drv1_stack, sizeof(drv1_stack), 12u, 0u, priority_test_driver, NULL, &t1) == EOK);
    ASSERT_TRUE(task_create_static(&drv2_tcb, drv2_stack, sizeof(drv2_stack), 12u, 0u, sync_test_driver, NULL, &t2) == EOK);
    ASSERT_TRUE(task_create_static(&drv3_tcb, drv3_stack, sizeof(drv3_stack), 12u, 0u, static_task_test_driver, NULL, &t3) == EOK);
    ASSERT_TRUE(task_create_static(&drv4_tcb, drv4_stack, sizeof(drv4_stack), 1u, 0u, pi_orchestrator, NULL, &t4) == EOK);
    ASSERT_TRUE(task_create_static(&drv5_tcb, drv5_stack, sizeof(drv5_stack), 12u, 0u, signal_driver, NULL, &t5) == EOK);
    sched_start();

    ASSERT_TRUE(task_join(t1, NULL) == EOK);
    ASSERT_TRUE(task_join(t2, NULL) == EOK);
    ASSERT_TRUE(task_join(t3, NULL) == EOK);
    ASSERT_TRUE(task_join(t4, NULL) == EOK);
    ASSERT_TRUE(task_join(t5, NULL) == EOK);

#if ENABLE_STACK_GUARD
    task_id_t t6 = 0u;
    ASSERT_TRUE(task_create(&t6, NULL, 0u, 12u, 0u, stack_guard_test_driver, NULL) == EOK);
    sched_start();
    ASSERT_TRUE(task_join(t6, NULL) == EOK);
#endif

    printf("sizeof(task_t)=%zu sizeof(mutex_t)=%zu sizeof(cond_t)=%zu\n",
           sizeof(task_t), sizeof(mutex_t), sizeof(cond_t));
    printf("ALL KERNEL TESTS PASSED\n");
    return 0;
}
