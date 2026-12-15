/**
 * @file kernel/include/kernel_status.h
 * @brief Native kernel status and error codes (independent of host/OS libc errno).
 */

#ifndef KERNEL_STATUS_H
#define KERNEL_STATUS_H

/** @brief Operation succeeded. */
#define K_OK          0
/** @brief Operation not permitted (e.g., unlocking unowned mutex). */
#define K_EPERM       1
/** @brief Resource temporarily unavailable or capacity exhausted. */
#define K_EAGAIN      11
/** @brief Out of memory or static pool capacity. */
#define K_ENOMEM      12
/** @brief Resource busy (e.g., destroying locked mutex or detaching joined task). */
#define K_EBUSY       16
/** @brief Invalid argument or configuration constraint violated. */
#define K_EINVAL      22
/** @brief Optional facility is not compiled into this kernel configuration. */
#define K_ENOSYS      38
/** @brief Arithmetic or time-unit conversion overflow. */
#define K_EOVERFLOW   75
/** @brief Wait or deadline timed out before condition was satisfied. */
#define K_ETIMEDOUT   110

#endif /* KERNEL_STATUS_H */
