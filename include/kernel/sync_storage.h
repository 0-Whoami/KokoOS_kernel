/**
 * @file kernel/include/sync_storage.h
 * @brief Opaque, shared storage types for the public and kernel sync APIs.
 */

#ifndef KERNEL_SYNC_STORAGE_H
#define KERNEL_SYNC_STORAGE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#define KERNEL_SYNC_ALIGNAS(type) alignas(type)
#else
#define KERNEL_SYNC_ALIGNAS(type) _Alignas(type)
#endif

/** @brief Opaque mutex storage; internal state is accessed through byte copies. */
struct mutex {
    KERNEL_SYNC_ALIGNAS(max_align_t) unsigned char storage[sizeof(void *) + 6u];
};

/** @brief Opaque condition-variable storage. */
struct cond {
    unsigned char storage[3u];
};

typedef struct mutex os_mutex_t;
typedef struct cond  os_cond_t;

#if defined(__cplusplus)
static_assert(sizeof(os_mutex_t) >= sizeof(void *) + 6u, "mutex storage too small");
static_assert(alignof(os_mutex_t) >= alignof(void *), "mutex storage alignment too small");
static_assert(sizeof(os_cond_t) >= 3u, "condition-variable storage too small");
#else
_Static_assert(sizeof(os_mutex_t) >= sizeof(void *) + 6u, "mutex storage too small");
_Static_assert(_Alignof(os_mutex_t) >= _Alignof(void *), "mutex storage alignment too small");
_Static_assert(sizeof(os_cond_t) >= 3u, "condition-variable storage too small");
_Static_assert(_Generic((uint8_t)0, unsigned char: 1, default: 0),
               "sync storage requires uint8_t to alias unsigned char");
#endif

#undef KERNEL_SYNC_ALIGNAS

#endif /* KERNEL_SYNC_STORAGE_H */
