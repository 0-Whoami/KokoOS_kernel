/**
 * @file kernel/include/kernel/critical.h
 * @brief Public interrupt-masking critical section helpers.
 */

#ifndef KERNEL_CRITICAL_H
#define KERNEL_CRITICAL_H

#include <kernel/config.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Enters a kernel-masked critical section and returns the previous state key.
 *
 * @return Opaque lock key to pass to critical_exit().
 */
uint32_t critical_enter(void);

/**
 * @brief Exits a kernel-masked critical section using the key returned by critical_enter().
 *
 * @param[in] key Opaque lock key from matching critical_enter().
 */
void critical_exit(uint32_t key);

#ifdef __cplusplus
}
#endif

#endif /* KERNEL_CRITICAL_H */
