/**
 * @file kernel/include/kernel_status.h
 * @brief Unified standard errno status codes (`EOK` on success, `-Exxx` on failure).
 */

#ifndef KERNEL_STATUS_H
#define KERNEL_STATUS_H

#ifndef EOK
/** @brief Operation succeeded. */
#define EOK 0
#endif
#ifndef EPERM
/** @brief Operation not permitted (e.g., unlocking unowned mutex). */
#define EPERM 1
#endif
#ifndef ENOENT
/** @brief No such file, device, or application entry. */
#define ENOENT 2
#endif
#ifndef EIO
/** @brief Input/output error. */
#define EIO 5
#endif
#ifndef EBADF
/** @brief Bad file descriptor or incompatible access mode. */
#define EBADF 9
#endif
#ifndef EAGAIN
/** @brief Resource temporarily unavailable or capacity exhausted. */
#define EAGAIN 11
#endif
#ifndef ENOMEM
/** @brief Out of memory or static pool capacity. */
#define ENOMEM 12
#endif
#ifndef EACCES
/** @brief Permission denied. */
#define EACCES 13
#endif
#ifndef EBUSY
/** @brief Resource busy (e.g., destroying locked mutex or detaching joined task). */
#define EBUSY 16
#endif
#ifndef ENODEV
/** @brief No such device. */
#define ENODEV 19
#endif
#ifndef EINVAL
/** @brief Invalid argument or configuration constraint violated. */
#define EINVAL 22
#endif
#ifndef EMFILE
/** @brief Too many open file descriptors. */
#define EMFILE 24
#endif
#ifndef ENOTTY
/** @brief Inappropriate I/O control operation. */
#define ENOTTY 25
#endif
#ifndef ENOSYS
/** @brief Optional facility is not compiled into this configuration. */
#define ENOSYS 38
#endif
#ifndef EOVERFLOW
/** @brief Arithmetic or time-unit conversion overflow. */
#define EOVERFLOW 75
#endif
#ifndef ETIMEDOUT
/** @brief Wait or deadline timed out before condition was satisfied. */
#define ETIMEDOUT 110
#endif

#endif /* KERNEL_STATUS_H */
