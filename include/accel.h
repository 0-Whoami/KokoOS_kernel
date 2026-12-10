/**
 * @file kernel/include/accel.h
 * @brief Compile-time hardware acceleration dispatch for CRC-32, memory copy, and DSP dot product.
 */

#ifndef ACCEL_H
#define ACCEL_H

#include "config_defaults.h"
#include <stddef.h>
#include <stdint.h>

#if HAS_CRC
/**
 * @brief Architecture-provided hardware CRC-32 accelerator backend.
 *
 * Implemented by the target board/architecture when `HAS_CRC` is non-zero.
 *
 * @param[in] seed  Initial CRC-32 value (`0u` for a fresh buffer, or prior result to chain).
 * @param[in] data  Input byte buffer (`NULL` permitted only when `bytes == 0`).
 * @param[in] bytes Number of bytes to process.
 * @return Updated 32-bit CRC-32 checksum.
 */
uint32_t arch_accel_crc32(uint32_t seed, const void *data, size_t bytes);

/**
 * @brief Computes a 32-bit CRC-32 checksum using the hardware accelerator backend.
 *
 * Dispatched at compile time to arch_accel_crc32() because `HAS_CRC` is non-zero.
 *
 * @param[in] seed  Initial CRC-32 value (`0u` for a fresh buffer, or prior result to chain).
 * @param[in] data  Input byte buffer (`NULL` permitted only when `bytes == 0`).
 * @param[in] bytes Number of bytes to process.
 * @return Updated 32-bit CRC-32 checksum.
 * @note Safe in task context; ISR safety depends on the arch_accel_crc32() implementation.
 */
static inline uint32_t accel_crc32(uint32_t seed, const void *data, size_t bytes)
{
    return arch_accel_crc32(seed, data, bytes);
}
#elif CRC32_FAST
/**
 * @brief Computes an IEEE 802.3 CRC-32 checksum using a 16-entry nibble table (`0xEDB88320u`).
 *
 * Selected at compile time when `HAS_CRC == 0` and `CRC32_FAST != 0`. Uses a 64-byte
 * `.rodata` nibble lookup table (2 lookups per byte) matching the bitwise reflected
 * `0xEDB88320u` polynomial with pre- and post-inversion (`~seed` / `~crc`).
 *
 * @param[in] seed  Initial CRC-32 value (`0u` for a fresh buffer, or prior result to chain).
 * @param[in] data  Input byte buffer (must be valid for `bytes` bytes when `bytes > 0`).
 * @param[in] bytes Number of bytes to process.
 * @return Updated 32-bit CRC-32 checksum.
 * @note Pure computation with no shared state; safe in both task and ISR contexts.
 */
static inline uint32_t accel_crc32(uint32_t seed, const void *data, size_t bytes)
{
    static const uint32_t tbl[16] = {
        0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu,
        0x76DC4190u, 0x6B6B51F4u, 0x4DB26158u, 0x5005713Cu,
        0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu,
        0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
    };
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = ~seed;
    for (size_t i = 0; i < bytes; i++) {
        crc ^= p[i];
        crc = (crc >> 4) ^ tbl[crc & 0x0Fu];
        crc = (crc >> 4) ^ tbl[crc & 0x0Fu];
    }
    return ~crc;
}
#else
/**
 * @brief Computes an IEEE 802.3 CRC-32 checksum in software (`0xEDB88320u`).
 *
 * Selected at compile time when `HAS_CRC == 0` and `CRC32_FAST == 0`. Uses bitwise
 * reflected polynomial `0xEDB88320u` with pre- and post-inversion (`~seed` / `~crc`).
 *
 * @param[in] seed  Initial CRC-32 value (`0u` for a fresh buffer, or prior result to chain).
 * @param[in] data  Input byte buffer (must be valid for `bytes` bytes when `bytes > 0`).
 * @param[in] bytes Number of bytes to process.
 * @return Updated 32-bit CRC-32 checksum.
 * @note Pure computation with no shared state; safe in both task and ISR contexts.
 */
static inline uint32_t accel_crc32(uint32_t seed, const void *data, size_t bytes)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t crc = ~seed;
    for (size_t i = 0; i < bytes; i++) {
        crc ^= p[i];
        for (int bit = 0; bit < 8; bit++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}
#endif

#if HAS_DMA
/**
 * @brief Architecture-provided DMA memory copy backend.
 *
 * Implemented by the target board/architecture when `HAS_DMA` is non-zero.
 *
 * @param[out] dst   Destination buffer (must be writable for `bytes` bytes).
 * @param[in]  src   Source buffer (must be readable for `bytes` bytes).
 * @param[in]  bytes Number of bytes to copy.
 * @pre `dst` and `src` must not overlap.
 */
void arch_accel_copy(void *dst, const void *src, size_t bytes);

/**
 * @brief Copies memory using the architecture DMA backend.
 *
 * Dispatched at compile time to arch_accel_copy() because `HAS_DMA` is non-zero.
 *
 * @param[out] dst   Destination buffer (must be writable for `bytes` bytes).
 * @param[in]  src   Source buffer (must be readable for `bytes` bytes).
 * @param[in]  bytes Number of bytes to copy.
 * @pre `dst` and `src` must not overlap.
 * @note Blocking and ISR safety depend on the arch_accel_copy() implementation.
 */
static inline void accel_copy(void *dst, const void *src, size_t bytes)
{
    arch_accel_copy(dst, src, bytes);
}
#else
/**
 * @brief Copies non-overlapping memory via `__builtin_memcpy`.
 *
 * Selected at compile time when `HAS_DMA == 0`.
 *
 * @param[out] dst   Destination buffer (must be writable for `bytes` bytes).
 * @param[in]  src   Source buffer (must be readable for `bytes` bytes).
 * @param[in]  bytes Number of bytes to copy.
 * @pre `dst` and `src` must not overlap (standard `memcpy` semantics).
 * @note Safe in both task and ISR contexts.
 */
static inline void accel_copy(void *dst, const void *src, size_t bytes)
{
    __builtin_memcpy(dst, src, bytes);
}
#endif

#if HAS_DSP && TARGET_ARMV7EM
/**
 * @brief Computes a 32-bit signed dot product of two `int16_t` vectors using ARMv7E-M `smlad`.
 *
 * Selected at compile time when both `HAS_DSP` and `TARGET_ARMV7EM` are non-zero.
 * Processes two elements per cycle via `smlad` and handles a trailing odd element in C.
 *
 * @param[in] a     First `int16_t` vector of at least `count` elements.
 * @param[in] b     Second `int16_t` vector of at least `count` elements.
 * @param[in] count Number of `int16_t` elements in each vector (`0` returns `0`).
 * @return Signed 32-bit sum of `a[i] * b[i]` for `0 <= i < count` (wraps modulo 2^32 on overflow).
 * @note Pure computation; safe in both task and ISR contexts.
 */
static inline int32_t accel_dot_i16(const int16_t *a, const int16_t *b, size_t count)
{
    int32_t sum = 0;
    size_t i = 0;
    for (; i + 1 < count; i += 2) {
        uint32_t pa = *(const uint32_t *)(const void *)(a + i);
        uint32_t pb = *(const uint32_t *)(const void *)(b + i);
        __asm__ volatile("smlad %0, %1, %2, %0" : "+r"(sum) : "r"(pa), "r"(pb));
    }
    if (i < count) {
        sum += (int32_t)a[i] * (int32_t)b[i];
    }
    return sum;
}
#else
/**
 * @brief Computes a 32-bit signed dot product of two `int16_t` vectors using scalar arithmetic.
 *
 * Selected at compile time when `HAS_DSP == 0` or `TARGET_ARMV7EM == 0`.
 *
 * @param[in] a     First `int16_t` vector of at least `count` elements.
 * @param[in] b     Second `int16_t` vector of at least `count` elements.
 * @param[in] count Number of `int16_t` elements in each vector (`0` returns `0`).
 * @return Signed 32-bit sum of `a[i] * b[i]` for `0 <= i < count`.
 * @note Pure computation; safe in both task and ISR contexts.
 */
static inline int32_t accel_dot_i16(const int16_t *a, const int16_t *b, size_t count)
{
    int32_t sum = 0;
    for (size_t i = 0; i < count; i++) {
        sum += (int32_t)a[i] * (int32_t)b[i];
    }
    return sum;
}
#endif

#endif /* ACCEL_H */
