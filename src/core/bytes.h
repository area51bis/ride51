/*
 * core/bytes.h - Little-endian numbers in byte buffers, as file formats
 * store them.
 *
 * Thread-safety: pure functions.
 */
#ifndef CORE_BYTES_H
#define CORE_BYTES_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

CORE_INLINE uint16_t core_get_le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

CORE_INLINE uint32_t core_get_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

CORE_INLINE void core_put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

CORE_INLINE void core_put_le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

CORE_INLINE void core_put_le64(uint8_t *p, uint64_t v)
{
    core_put_le32(p, (uint32_t)v);
    core_put_le32(p + 4, (uint32_t)(v >> 32));
}

CORE_EXTERN_C_END

#endif /* CORE_BYTES_H */
