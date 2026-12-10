#ifndef PTHREAD_H
#define PTHREAD_H

#include <stddef.h>
#include <stdint.h>

typedef uint16_t pthread_t;

typedef struct {
    void    *stack_addr;
    size_t   stack_size;
    uint8_t  priority;
    uint8_t  detached;
} pthread_attr_t;

typedef struct {
    uint8_t owner;
    uint8_t wait_head;
    uint8_t wait_tail;
    uint8_t locked;
    uint8_t type;
} pthread_mutex_t;

typedef struct {
    uint8_t type;
} pthread_mutexattr_t;

typedef struct {
    uint8_t wait_head;
    uint8_t wait_tail;
} pthread_cond_t;

typedef struct {
    uint8_t unused;
} pthread_condattr_t;

#define PTHREAD_CREATE_JOINABLE 0
#define PTHREAD_CREATE_DETACHED 1

#define PTHREAD_MUTEX_INITIALIZER { 0xFFu, 0xFFu, 0xFFu, 0u, 0u }
#define PTHREAD_COND_INITIALIZER  { 0xFFu, 0xFFu }

/** Initializes thread attributes with default stack size and priority. */
int pthread_attr_init(pthread_attr_t *attr);

/** Destroys thread attributes object. */
int pthread_attr_destroy(pthread_attr_t *attr);

/** Sets explicit stack buffer and size in thread attributes. */
int pthread_attr_setstack(pthread_attr_t *attr, void *stack_addr, size_t stack_size);

/** Sets stack size in bytes in thread attributes. */
int pthread_attr_setstacksize(pthread_attr_t *attr, size_t stack_size);

/** Sets detach state (PTHREAD_CREATE_JOINABLE or PTHREAD_CREATE_DETACHED). */
int pthread_attr_setdetachstate(pthread_attr_t *attr, int detachstate);

/** Sets thread priority (0 = highest). */
int pthread_attr_setpriority(pthread_attr_t *attr, uint8_t priority);

/** Creates a new thread. Returns 0 on success or positive errno. */
int pthread_create(pthread_t *restrict thread, const pthread_attr_t *restrict attr,
                   void *(*start_routine)(void *), void *restrict arg);

/** Terminates calling thread and makes retval available to pthread_join(). */
_Noreturn void pthread_exit(void *retval);

/** Waits for thread termination and retrieves its exit value. */
int pthread_join(pthread_t thread, void **retval);

/** Marks thread as detached so resources release automatically on exit. */
int pthread_detach(pthread_t thread);

/** Returns the calling thread's ID. */
pthread_t pthread_self(void);

/** Yields execution to another ready thread. */
int pthread_yield(void);

/** Initializes a mutex. */
int pthread_mutex_init(pthread_mutex_t *restrict mutex,
                       const pthread_mutexattr_t *restrict attr);

/** Destroys an unlocked mutex. */
int pthread_mutex_destroy(pthread_mutex_t *mutex);

/** Acquires a mutex, blocking if already held. */
int pthread_mutex_lock(pthread_mutex_t *mutex);

/** Attempts to acquire a mutex without blocking; returns EBUSY if held. */
int pthread_mutex_trylock(pthread_mutex_t *mutex);

/** Releases a mutex held by the calling thread. */
int pthread_mutex_unlock(pthread_mutex_t *mutex);

/** Initializes a condition variable. */
int pthread_cond_init(pthread_cond_t *restrict cond,
                      const pthread_condattr_t *restrict attr);

/** Destroys a condition variable. */
int pthread_cond_destroy(pthread_cond_t *cond);

/** Atomically unlocks mutex and waits on cond, re-acquiring mutex on wakeup. */
int pthread_cond_wait(pthread_cond_t *restrict cond,
                      pthread_mutex_t *restrict mutex);

/** Wakes one thread waiting on cond. */
int pthread_cond_signal(pthread_cond_t *cond);

/** Wakes all threads waiting on cond. */
int pthread_cond_broadcast(pthread_cond_t *cond);

#endif /* PTHREAD_H */
