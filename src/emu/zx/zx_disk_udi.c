/*
 * emu/zx/zx_disk_udi.c - UDI images (see zx_disk_image.h).
 *
 * "UDI!", the file's size less the CRC (4 bytes), the version (0), the
 * last cylinder, the last side, a byte 0, the extended header's length
 * (4 bytes; skipped); then every track, cylinder by cylinder and side by
 * side: its type (00h: MFM), its length (2 bytes), its bytes and a bit
 * per byte, the first byte's in bit 0 of the first, set for a byte written
 * with a missing clock (a sync); then the CRC-32 of the bytes before it,
 * as the format's description computes it (zlib's from FFFFFFFFh; a file
 * with zlib's own from 0 is taken too). Little-endian.
 */
#include "emu/zx/zx_disk_image.h"

#include "core/alloc.h"
#include "core/bytes.h"
#include "core/checksum.h"

#include <string.h>

#define HEADER      16u
#define TYPE_MFM    0x00u
#define CRC_START   0xFFFFFFFFu   /* the description's */

static size_t clock_bytes(size_t length)
{
    return (length + 7u) / 8u;
}

CoreStatus zx_disk_open_udi(ZxDisk *d, const uint8_t *data, size_t size, CoreError *error)
{
    unsigned cylinders, sides, c, s;
    size_t at;
    uint32_t stored;
    if (size < HEADER + 4u || memcmp(data, "UDI!", 4) != 0 ||
        core_get_le32(data + 4) != size - 4u) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "UDI: not a UDI image");
    }
    stored = core_get_le32(data + size - 4u);
    if (core_crc32(CRC_START, data, size - 4u) != stored &&
        core_crc32(0, data, size - 4u) != stored) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "UDI: its CRC is wrong");
    }
    cylinders = data[9] + 1u;
    sides = data[10] + 1u;
    at = HEADER + core_get_le32(data + 12);
    if (cylinders > ZX_DISK_MAX_CYLINDERS || sides > 2u) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "UDI: %u cylinders and %u sides (a drive has up to %u and 2)",
                              cylinders, sides, ZX_DISK_MAX_CYLINDERS);
    }
    zx_disk_create(d, cylinders, sides);
    for (c = 0; c < cylinders; c++) {
        for (s = 0; s < sides; s++) {
            size_t length, i;
            const uint8_t *bytes, *clocks;
            if (size - 4u - at < 3u) {
                return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                      "UDI: cut at track %u side %u", c, s);
            }
            if (data[at] != TYPE_MFM) {
                return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                      "UDI: track %u side %u is of type %02Xh (only MFM tracks, "
                                      "00h, are emulated)", c, s, data[at]);
            }
            length = core_get_le16(data + at + 1);
            if (length > ZX_DISK_TRACK_BYTES ||
                size - 4u - at - 3u < length + clock_bytes(length)) {
                return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                      "UDI: track %u side %u of %zu bytes (a revolution is %u)",
                                      c, s, length, ZX_DISK_TRACK_BYTES);
            }
            bytes = data + at + 3;
            clocks = bytes + length;
            for (i = 0; i < length; i++) {
                zx_disk_write(d, c, s, (unsigned)i, bytes[i], (clocks[i >> 3] >> (i & 7u)) & 1u);
            }
            at += 3u + length + clock_bytes(length);
        }
    }
    return CORE_STATUS_OK;
}

CoreStatus zx_disk_save_udi(const ZxDisk *d, uint8_t **out, size_t *size, CoreError *error)
{
    size_t track = 3u + ZX_DISK_TRACK_BYTES + clock_bytes(ZX_DISK_TRACK_BYTES);
    size_t total = HEADER + (size_t)d->cylinders * d->sides * track + 4u, at = HEADER;
    uint8_t *u = (uint8_t *)core_alloc_zero(total);
    unsigned c, s, i;
    CORE_UNUSED(error);
    memcpy(u, "UDI!", 4);
    core_put_le32(u + 4, (uint32_t)(total - 4u));
    u[9] = (uint8_t)(d->cylinders - 1u);
    u[10] = (uint8_t)(d->sides - 1u);
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            uint8_t *clocks = u + at + 3u + ZX_DISK_TRACK_BYTES;
            u[at] = TYPE_MFM;
            core_put_le16(u + at + 1, ZX_DISK_TRACK_BYTES);
            memcpy(u + at + 3, zx_disk_track(d, c, s), ZX_DISK_TRACK_BYTES);
            for (i = 0; i < ZX_DISK_TRACK_BYTES; i++) {
                if (zx_disk_clockless(d, c, s, i)) {
                    clocks[i >> 3] |= (uint8_t)(1u << (i & 7u));
                }
            }
            at += track;
        }
    }
    core_put_le32(u + at, core_crc32(CRC_START, u, at));
    *out = u;
    *size = total;
    return CORE_STATUS_OK;
}
