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

static volatile int log_index;
static int order_log[8];

static void record_step(int value)
{
    ASSERT_TRUE(log_index < 8);
    order_log[log_index++] = value;
}

static void *high_priority_worker(void *arg)
{
    int id = *(int *)arg;
    errno = 100 + id;
    record_step(id);
    sched_sleep_ticks(5);
    ASSERT_TRUE(errno == 100 + id);
    return (void *)(uintptr_t)(id * 10);
}

static void *low_priority_worker(void *arg)
{
    int id = *(int *)arg;
    errno = 200 + id;
    record_step(id);
    pthread_yield();
    ASSERT_TRUE(errno == 200 + id);
    pthread_exit((void *)(uintptr_t)(id * 10));
}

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

static pthread_mutex_t sync_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t sync_cond = PTHREAD_COND_INITIALIZER;
static int shared_ready;
static int shared_counter;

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

static task_t static_tcb;
static uint8_t static_stack[DEFAULT_STACK_SIZE] __attribute__((aligned(16)));
static volatile int static_det_done;
static volatile int static_detach_done;

static void *static_join_worker(void *arg)
{
    ASSERT_TRUE((uintptr_t)arg == 0x1234u);
    return (void *)(uintptr_t)0x5678u;
}

static void *static_det_worker(void *arg)
{
    ASSERT_TRUE((uintptr_t)arg == 0xCAFEu);
    static_det_done = 1;
    sched_task_exit((void *)(uintptr_t)0xDEADu);
}

static void *static_detach_worker(void *arg)
{
    int sleep_first = *(int *)arg;
    if (sleep_first) {
        sched_sleep_ticks(2);
    }
    static_detach_done = 1;
    return NULL;
}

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

    return NULL;
}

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

    printf("sizeof(task_t)=%zu sizeof(pthread_mutex_t)=%zu sizeof(pthread_cond_t)=%zu\n",
           sizeof(task_t), sizeof(pthread_mutex_t), sizeof(pthread_cond_t));
    printf("ALL KERNEL TESTS PASSED\n");
    return 0;
}
