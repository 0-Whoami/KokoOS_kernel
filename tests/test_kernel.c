/**
 * @file kernel/tests/test_kernel.c
 * @brief Standalone kernel verification suite covering priorities, sync primitives, accel, and static tasks.
 */

#include "accel.h"
#include "arch.h"
#include "errno.h"
#include "pthread.h"
#include "sched.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

_Static_assert(sizeof(pthread_mutex_t) == 5, "pthread_mutex_t must be 5 bytes");
_Static_assert(sizeof(pthread_cond_t) == 2, "pthread_cond_t must be 2 bytes");

/** @brief Asserts that @p cond evaluates non-zero; prints file/line and exits with status 1 on failure. */
#define ASSERT_TRUE(cond)                                                   \
    do                                                                      \
    {                                                                       \
        if (!(cond))                                                        \
        {                                                                   \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
            exit(1);                                                        \
        }                                                                   \
    } while (0)

/** @brief Next write index (0..7) into @ref order_log; reset per test run in priority_test_driver(). */
static volatile int log_index;
/** @brief Execution-order trace buffer storing up to 8 worker IDs recorded by record_step(). */
static int order_log[8];

/**
 * @brief Appends a worker step marker to @ref order_log.
 * @param value Integer step identifier to record.
 */
static void record_step(int value)
{
    ASSERT_TRUE(log_index < 8);
    order_log[log_index++] = value;
}

/**
 * @brief High-priority test worker verifying preemption, per-task errno across sleep, and exit value.
 * @param arg Pointer to an `int` worker ID.
 * @return `(void *)(uintptr_t)(id * 10)` passed back to pthread_join().
 */
static void *high_priority_worker(void *arg)
{
    int id = *(int *)arg;
    errno = 100 + id;
    record_step(id);
    sched_sleep_ticks(5);
    ASSERT_TRUE(errno == 100 + id);
    return (void *)(uintptr_t)(id * 10);
}

/**
 * @brief Low-priority test worker verifying yield, per-task errno isolation, and pthread_exit().
 * @param arg Pointer to an `int` worker ID.
 * @return Never returns directly; exits via pthread_exit() with `(void *)(uintptr_t)(id * 10)`.
 */
static void *low_priority_worker(void *arg)
{
    int id = *(int *)arg;
    errno = 200 + id;
    record_step(id);
    pthread_yield();
    ASSERT_TRUE(errno == 200 + id);
    pthread_exit((void *)(uintptr_t)(id * 10));
}

/**
 * @brief Test driver verifying priority preemption order and join return values.
 * @param arg Unused argument.
 * @return NULL on completion.
 */
static void *priority_test_driver(void *arg)
{
    (void)arg;
    static int high_id = 1;
    static int low_id = 2;

    pthread_attr_t attr_high;
    pthread_attr_t attr_low;
    pthread_attr_init(&attr_high);
    pthread_attr_init(&attr_low);
    pthread_attr_setpriority(&attr_high, 2);
    pthread_attr_setpriority(&attr_low, 20);

    pthread_t t_low = 0;
    pthread_t t_high = 0;

    log_index = 0;
    ASSERT_TRUE(pthread_create(&t_low, &attr_low, low_priority_worker, &low_id) == 0);
    ASSERT_TRUE(pthread_create(&t_high, &attr_high, high_priority_worker, &high_id) == 0);

    void *ret_high = NULL;
    void *ret_low = NULL;
    ASSERT_TRUE(pthread_join(t_high, &ret_high) == 0);
    ASSERT_TRUE(pthread_join(t_low, &ret_low) == 0);
    ASSERT_TRUE((uintptr_t)ret_high == 10u);
    ASSERT_TRUE((uintptr_t)ret_low == 20u);
    /* High priority (1) preempted immediately and ran before low priority (2). */
    ASSERT_TRUE(order_log[0] == 1 && order_log[1] == 2);
    return NULL;
}

/** @brief Mutex protecting @ref shared_ready, @ref shared_counter, and @ref sync_cond wait predicate. */
static MUTEX_DEFINE(sync_mutex);
/** @brief Condition variable signaled by cond_producer() once @ref shared_ready is set. */
static COND_DEFINE(sync_cond);
/** @brief Producer-ready predicate (0 or 1); protected by @ref sync_mutex. */
static int shared_ready;
/** @brief Shared accumulator verified to equal 42 after producer/consumer completion; protected by @ref sync_mutex. */
static int shared_counter;

/**
 * @brief Condition-variable consumer waiting on @ref sync_cond before incrementing @ref shared_counter.
 * @param arg Unused argument.
 * @return NULL on completion.
 */
static void *cond_consumer(void *arg)
{
    (void)arg;
    ASSERT_TRUE(pthread_mutex_lock(&sync_mutex) == 0);
    while (!shared_ready)
    {
        ASSERT_TRUE(pthread_cond_wait(&sync_cond, &sync_mutex) == 0);
    }
    shared_counter += 41;
    ASSERT_TRUE(pthread_mutex_unlock(&sync_mutex) == 0);
    return NULL;
}

/**
 * @brief Condition-variable producer verifying EBUSY trylock, setting @ref shared_ready, and signaling.
 * @param arg Unused argument.
 * @return NULL on completion.
 */
static void *cond_producer(void *arg)
{
    (void)arg;
    ASSERT_TRUE(pthread_mutex_lock(&sync_mutex) == 0);
    ASSERT_TRUE(pthread_mutex_trylock(&sync_mutex) == EBUSY);
    shared_counter = 1;
    shared_ready = 1;
    ASSERT_TRUE(pthread_cond_signal(&sync_cond) == 0);
    ASSERT_TRUE(pthread_mutex_unlock(&sync_mutex) == 0);
    return NULL;
}

/**
 * @brief Test driver exercising mutex lock/trylock/unlock/destroy and condvar wait/signal/destroy.
 * @param arg Unused argument.
 * @return NULL on completion.
 */
static void *sync_test_driver(void *arg)
{
    (void)arg;
    shared_ready = 0;
    shared_counter = 0;

    pthread_attr_t attr_c;
    pthread_attr_t attr_p;
    pthread_attr_init(&attr_c);
    pthread_attr_init(&attr_p);
    pthread_attr_setpriority(&attr_c, 4);
    pthread_attr_setpriority(&attr_p, 8);

    pthread_t c = 0;
    pthread_t p = 0;
    ASSERT_TRUE(pthread_create(&c, &attr_c, cond_consumer, NULL) == 0);
    ASSERT_TRUE(pthread_create(&p, &attr_p, cond_producer, NULL) == 0);
    ASSERT_TRUE(pthread_join(c, NULL) == 0);
    ASSERT_TRUE(pthread_join(p, NULL) == 0);
    ASSERT_TRUE(shared_counter == 42);
    ASSERT_TRUE(pthread_mutex_destroy(&sync_mutex) == 0);
    ASSERT_TRUE(pthread_cond_destroy(&sync_cond) == 0);
    return NULL;
}

/**
 * @brief Verifies compile-time hardware/fallback primitives (CRC32, copy, int16 dot product).
 */
static void test_accel_primitives(void)
{
    const char msg[] = "123456789";
    uint32_t crc = accel_crc32(0u, msg, 9u);
    ASSERT_TRUE(crc == 0xCBF43926u);

    char copy_buf[16] = {0};
    accel_copy(copy_buf, msg, 10u);
    ASSERT_TRUE(strcmp(copy_buf, msg) == 0);

    const int16_t a[4] = {1, -2, 3, 4};
    const int16_t b[4] = {5, 6, -7, 8};
    ASSERT_TRUE(accel_dot_i16(a, b, 4u) == (5 - 12 - 21 + 32));
}

/** @brief Reusable static TCB exercised across joinable, detached, and detach tests. */
static task_t static_tcb;
/** @brief TASK_STACK_ALIGN-aligned static stack buffer (DEFAULT_STACK_SIZE bytes) paired with @ref static_tcb. */
static TASK_STACK_DEFINE(static_stack, DEFAULT_STACK_SIZE);
/** @brief Static target TCB/stack used to test sched_task_detach() EBUSY while joined. */
TASK_DEFINE(busy_target, DEFAULT_STACK_SIZE);
/** @brief Static detacher TCB/stack used to test sched_task_detach() EBUSY while joined. */
TASK_DEFINE(busy_detacher, DEFAULT_STACK_SIZE);
/** @brief Completion flag (0 or 1) set by static_det_worker() before exiting. */
static volatile int static_det_done;
/** @brief Completion flag (0 or 1) set by static_detach_worker() before returning. */
static volatile int static_detach_done;
/** @brief Return code observed by detach_busy_worker() when detaching a joined task. */
static volatile int detach_busy_rc;

/**
 * @brief Joinable static task worker verifying argument delivery and exit value propagation.
 * @param arg Expected constant `(void *)(uintptr_t)0x1234u`.
 * @return `(void *)(uintptr_t)0x5678u` retrieved via sched_task_join().
 */
static void *static_join_worker(void *arg)
{
    ASSERT_TRUE((uintptr_t)arg == 0x1234u);
    return (void *)(uintptr_t)0x5678u;
}

/**
 * @brief Detached static task worker verifying argument delivery and explicit sched_task_exit().
 * @param arg Expected constant `(void *)(uintptr_t)0xCAFEu`.
 * @return Never returns; exits via sched_task_exit().
 */
static void *static_det_worker(void *arg)
{
    ASSERT_TRUE((uintptr_t)arg == 0xCAFEu);
    static_det_done = 1;
    sched_task_exit((void *)(uintptr_t)0xDEADu);
}

/**
 * @brief Static task worker used to test sched_task_detach() both while sleeping and post-exit.
 * @param arg Pointer to an `int` flag; non-zero sleeps 2 ticks before marking completion.
 * @return NULL on completion.
 */
static void *static_detach_worker(void *arg)
{
    int sleep_first = *(int *)arg;
    if (sleep_first) {
        sched_sleep_ticks(2);
    }
    static_detach_done = 1;
    return NULL;
}

/**
 * @brief Worker that attempts sched_task_detach() on a task with a blocked joiner.
 * @param arg Target task ID cast via `(void *)(uintptr_t)target_id`.
 * @return NULL on completion.
 */
static void *detach_busy_worker(void *arg)
{
    uint16_t target_id = (uint16_t)(uintptr_t)arg;
    detach_busy_rc = sched_task_detach(target_id);
    return NULL;
}

/**
 * @brief Test driver validating sched_task_create_static() error checks, reuse, join, and detach.
 * @param arg Unused argument.
 * @return NULL on completion.
 */
static void *static_task_test_driver(void *arg)
{
    (void)arg;
    uint16_t sid = 0;

    /* Invalid parameter checks */
    ASSERT_TRUE(sched_task_create_static(NULL, static_stack, sizeof(static_stack),
                                         10, 0, static_join_worker, NULL, &sid) == EINVAL);
    ASSERT_TRUE(sched_task_create_static(&static_tcb, NULL, sizeof(static_stack),
                                         10, 0, static_join_worker, NULL, &sid) == EINVAL);
    ASSERT_TRUE(sched_task_create_static(&static_tcb, static_stack, 256u,
                                         10, 0, static_join_worker, NULL, &sid) == EINVAL);
    ASSERT_TRUE(sched_task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                         10, 0, NULL, NULL, &sid) == EINVAL);
    ASSERT_TRUE(sched_task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                         (uint8_t)(MAX_PRIORITIES - 1), 0,
                                         static_join_worker, NULL, &sid) == EINVAL);

    /* Joinable static task + exit_value/arg union check */
    ASSERT_TRUE(sched_task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                         8, 0, static_join_worker,
                                         (void *)(uintptr_t)0x1234u, &sid) == 0);
    ASSERT_TRUE(sid > 0 && sid < MAX_TASKS);
    void *ret = NULL;
    ASSERT_TRUE(sched_task_join(sid, &ret) == 0);
    ASSERT_TRUE((uintptr_t)ret == 0x5678u);
    ASSERT_TRUE(static_tcb.state == TASK_UNUSED);

    /* Reuse same static TCB/stack for detached static task */
    static_det_done = 0;
    ASSERT_TRUE(sched_task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                         8, 1, static_det_worker,
                                         (void *)(uintptr_t)0xCAFEu, &sid) == 0);
    ASSERT_TRUE(sched_task_join(sid, NULL) == EINVAL);
    while (!static_det_done) {
        sched_sleep_ticks(1);
    }
    sched_sleep_ticks(1);
    ASSERT_TRUE(static_tcb.state == TASK_UNUSED);

    /* Detach joinable static task while running */
    static int sleep_yes = 1;
    static_detach_done = 0;
    ASSERT_TRUE(sched_task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                         15, 0, static_detach_worker, &sleep_yes, &sid) == 0);
    ASSERT_TRUE(sched_task_detach(sid) == 0);
    while (!static_detach_done) {
        sched_sleep_ticks(1);
    }
    sched_sleep_ticks(1);
    ASSERT_TRUE(static_tcb.state == TASK_UNUSED);

    /* Detach joinable static task after it has exited (TASK_DEAD -> TASK_UNUSED) */
    static int sleep_no = 0;
    static_detach_done = 0;
    ASSERT_TRUE(sched_task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                         6, 0, static_detach_worker, &sleep_no, &sid) == 0);
    ASSERT_TRUE(static_detach_done == 1);
    ASSERT_TRUE(static_tcb.state == TASK_DEAD);
    ASSERT_TRUE(sched_task_detach(sid) == 0);
    ASSERT_TRUE(static_tcb.state == TASK_UNUSED);

#if ENABLE_TASK_JOIN
    /* Detach while another task is already blocked in sched_task_join() must return EBUSY */
    uint16_t target_id = 0;
    uint16_t detacher_id = 0;
    detach_busy_rc = -1;
    static_detach_done = 0;
    ASSERT_TRUE(sched_task_create_static(&busy_target_tcb, busy_target_stack,
                                         sizeof(busy_target_stack), 13, 0,
                                         static_detach_worker, &sleep_yes, &target_id) == 0);
    ASSERT_TRUE(sched_task_create_static(&busy_detacher_tcb, busy_detacher_stack,
                                         sizeof(busy_detacher_stack), 14, 0,
                                         detach_busy_worker,
                                         (void *)(uintptr_t)target_id, &detacher_id) == 0);
    ASSERT_TRUE(sched_task_join(target_id, NULL) == 0);
    ASSERT_TRUE(sched_task_join(detacher_id, NULL) == 0);
    ASSERT_TRUE(detach_busy_rc == EBUSY);
    ASSERT_TRUE(static_detach_done == 1);
#endif

    return NULL;
}

#if ENABLE_STACK_GUARD
/** @brief Number of times sched_on_stack_overflow() was invoked during stack-guard tests. */
static volatile int stack_overflow_hits;
/** @brief Last TCB pointer passed to sched_on_stack_overflow(). */
static task_t *volatile stack_overflow_task;

/**
 * @brief Test override recording overflow notifications and restoring the guard canary.
 * @param task Task whose stack guard failed during reschedule.
 */
void sched_on_stack_overflow(task_t *task)
{
    stack_overflow_task = task;
    stack_overflow_hits++;
    arch_stack_guard_init(task->stack_base, sizeof(static_stack));
}

/**
 * @brief Worker that corrupts its own stack guard canary and yields to trigger detection.
 * @param arg Unused argument.
 * @return NULL on completion.
 */
static void *stack_overflow_worker(void *arg)
{
    (void)arg;
    ASSERT_TRUE(arch_stack_guard_check(static_stack, static_tcb.stack_ptr) == 1);

    /* Locate and zero the canary word in the lower half of static_stack. */
    volatile uint32_t *words = (volatile uint32_t *)static_stack;
    size_t scan_words = (sizeof(static_stack) / 2u) / sizeof(uint32_t);
    int corrupted = 0;
    for (size_t i = 0; i < scan_words; i++) {
        if (words[i] == 0xA5A55A5Au) {
            uint32_t saved = words[i];
            words[i] = 0u;
            if (!arch_stack_guard_check(static_stack, static_tcb.stack_ptr)) {
                corrupted = 1;
                break;
            }
            words[i] = saved;
        }
    }
    ASSERT_TRUE(corrupted == 1);

    sched_yield();
    return NULL;
}

/**
 * @brief Verifies arch_stack_guard_init/check() and scheduler overflow callback invocation.
 * @param arg Unused argument.
 * @return NULL on completion.
 */
static void *stack_guard_test_driver(void *arg)
{
    (void)arg;
    static TASK_STACK_DEFINE(guard_buf, 2048);
    memset(guard_buf, 0, sizeof(guard_buf));
    arch_stack_guard_init(guard_buf, sizeof(guard_buf));
    ASSERT_TRUE(arch_stack_guard_check(guard_buf, (const uint32_t *)guard_buf) == 1);
    memset(guard_buf, 0, sizeof(guard_buf));
    ASSERT_TRUE(arch_stack_guard_check(guard_buf, (const uint32_t *)guard_buf) == 0);

    stack_overflow_hits = 0;
    stack_overflow_task = NULL;
    memset(static_stack, 0, sizeof(static_stack) / 2u);
    uint16_t sid = 0;
    ASSERT_TRUE(sched_task_create_static(&static_tcb, static_stack, sizeof(static_stack),
                                         8, 0, stack_overflow_worker, NULL, &sid) == 0);
    ASSERT_TRUE(sched_task_join(sid, NULL) == 0);
    ASSERT_TRUE(stack_overflow_hits == 1);
    ASSERT_TRUE(stack_overflow_task == &static_tcb);
    ASSERT_TRUE(static_tcb.state == TASK_UNUSED);
    return NULL;
}
#endif

/**
 * @brief Entry point for the standalone kernel test runner.
 * @return 0 if all kernel tests pass (exits with 1 via ASSERT_TRUE on failure).
 */
int main(void)
{
    test_accel_primitives();

    sched_init();
    pthread_t t1 = 0;
    pthread_t t2 = 0;
    pthread_t t3 = 0;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setpriority(&attr, 12);

    ASSERT_TRUE(pthread_create(&t1, &attr, priority_test_driver, NULL) == 0);
    ASSERT_TRUE(pthread_create(&t2, &attr, sync_test_driver, NULL) == 0);
    ASSERT_TRUE(pthread_create(&t3, &attr, static_task_test_driver, NULL) == 0);
    sched_start();

    ASSERT_TRUE(pthread_join(t1, NULL) == 0);
    ASSERT_TRUE(pthread_join(t2, NULL) == 0);
    ASSERT_TRUE(pthread_join(t3, NULL) == 0);

#if ENABLE_STACK_GUARD
    pthread_t t4 = 0;
    ASSERT_TRUE(pthread_create(&t4, &attr, stack_guard_test_driver, NULL) == 0);
    sched_start();
    ASSERT_TRUE(pthread_join(t4, NULL) == 0);
#endif

    printf("sizeof(task_t)=%zu sizeof(pthread_mutex_t)=%zu sizeof(pthread_cond_t)=%zu\n",
           sizeof(task_t), sizeof(pthread_mutex_t), sizeof(pthread_cond_t));
    printf("ALL KERNEL TESTS PASSED\n");
    return 0;
}
