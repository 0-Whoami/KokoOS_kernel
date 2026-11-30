#ifndef ACCEL_H
#define ACCEL_H

#include "config_defaults.h"
#include <stddef.h>
#include <stdint.h>

#if HAS_CRC
uint32_t arch_accel_crc32(uint32_t seed, const void *data, size_t bytes);

static inline uint32_t accel_crc32(uint32_t seed, const void *data, size_t bytes)
{
    return arch_accel_crc32(seed, data, bytes);
}
#else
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
void arch_accel_copy(void *dst, const void *src, size_t bytes);

static inline void accel_copy(void *dst, const void *src, size_t bytes)
{
    arch_accel_copy(dst, src, bytes);
}
#else
static inline void accel_copy(void *dst, const void *src, size_t bytes)
{
    __builtin_memcpy(dst, src, bytes);
}
#endif

#if HAS_DSP && TARGET_ARMV7EM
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
