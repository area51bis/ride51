/*
 * emu/zx/zx_disk_fdi.c - FDI images (see zx_disk_image.h).
 *
 * "FDI", write protection (1: on), cylinders and sides (2 bytes each),
 * the description's offset, the data's offset, the extra header's length
 * (2 bytes each); after the extra header each track, cylinder by
 * cylinder and side by side: its data's offset from the data's (4
 * bytes), 2 reserved, its sector count, and each sector: C, H, R, N, its
 * flags and its data's offset from the track's (2 bytes). The flags:
 * bit N (N, the size code, up to 5) set when its CRC is good, bit 6
 * (Unreal's) when it has no data, bit 7 when its mark is deleted. Little-
 * endian.
 */
#include "emu/zx/zx_disk_image.h"

#include "core/alloc.h"
#include "core/bytes.h"

#include <string.h>

#define HEADER      14u
#define TRACK_HEAD  7u
#define SECTOR_HEAD 7u
static const ZxDiskLayout LAYOUT = { 60, false };   /* the WD1793's gaps */
#define FLAG_NO_DATA 0x40u
#define FLAG_DELETED 0x80u

/* The CRC flag of size code `n` (none above 5: bits 6 and 7 mean
 * something else, so such a sector's CRC is taken as good). */
static uint8_t crc_flag(uint8_t n)
{
    return n <= 5u ? (uint8_t)(1u << n) : 0u;
}

static uint8_t sector_flags(uint8_t fdi, uint8_t n)
{
    uint8_t flags = 0;
    if (crc_flag(n) != 0 && !(fdi & crc_flag(n))) {
        flags |= ZX_SECTOR_BAD_DATA;
    }
    if ((fdi & FLAG_NO_DATA) && n != 6u) {
        flags |= ZX_SECTOR_NO_DATA;
    }
    if ((fdi & FLAG_DELETED) && n != 7u) {
        flags |= ZX_SECTOR_DELETED;
    }
    return flags;
}

CoreStatus zx_disk_open_fdi(ZxDisk *d, const uint8_t *data, size_t size, CoreError *error)
{
    unsigned cylinders, sides, c, s, i;
    size_t at, base;
    if (size < HEADER || memcmp(data, "FDI", 3) != 0) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "FDI: not an FDI image");
    }
    cylinders = core_get_le16(data + 4);
    sides = core_get_le16(data + 6);
    base = core_get_le16(data + 10);
    at = HEADER + core_get_le16(data + 12);
    if (cylinders == 0 || cylinders > ZX_DISK_MAX_CYLINDERS || sides == 0 || sides > 2u) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "FDI: %u cylinders and %u sides (a drive has up to %u and 2)",
                              cylinders, sides, ZX_DISK_MAX_CYLINDERS);
    }
    zx_disk_create(d, cylinders, sides);
    d->write_protected = data[3] == 1u;
    for (c = 0; c < cylinders; c++) {
        for (s = 0; s < sides; s++) {
            ZxDiskSector sectors[ZX_DISK_MOST_SECTORS];
            size_t track;
            unsigned count;
            if (size < at + TRACK_HEAD || size < at + TRACK_HEAD + data[at + 6] * SECTOR_HEAD) {
                return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                      "FDI: cut at track %u side %u", c, s);
            }
            track = base + core_get_le32(data + at);
            count = data[at + 6];
            if (count > ZX_DISK_MOST_SECTORS) {
                return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                      "FDI: track %u side %u has %u sectors", c, s, count);
            }
            at += TRACK_HEAD;
            for (i = 0; i < count; i++, at += SECTOR_HEAD) {
                ZxDiskSector *x = &sectors[i];
                size_t from = track + core_get_le16(data + at + 5);
                memset(x, 0, sizeof *x);
                x->track = data[at];
                x->side = data[at + 1];
                x->sector = data[at + 2];
                x->size_code = data[at + 3];
                x->flags = sector_flags(data[at + 4], x->size_code);
                x->data = data + from;
                if (!(x->flags & ZX_SECTOR_NO_DATA) &&
                    (from > size || size - from < zx_disk_sector_length(x->size_code))) {
                    return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                          "FDI: track %u side %u: sector %u's data is past the "
                                          "file's end", c, s, x->sector);
                }
            }
            if (!zx_disk_format_track(d, c, s, sectors, count, &LAYOUT)) {
                return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                      "FDI: track %u side %u's sectors do not fit in a track",
                                      c, s);
            }
        }
    }
    return CORE_STATUS_OK;
}

CoreStatus zx_disk_save_fdi(const ZxDisk *d, uint8_t **out, size_t *size, CoreError *error)
{
    ZxDiskFound found[ZX_DISK_MOST_SECTORS];
    unsigned c, s, i, n, sectors = 0;
    size_t heads, data_bytes = 0, at, base, track_data = 0;
    uint8_t *f;
    CORE_UNUSED(error);
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            n = zx_disk_scan(d, c, s, found, ZX_DISK_MOST_SECTORS);
            sectors += n;
            for (i = 0; i < n; i++) {
                if (!(found[i].flags & ZX_SECTOR_NO_DATA)) {
                    data_bytes += zx_disk_sector_length(found[i].size_code);
                }
            }
        }
    }
    heads = (size_t)d->cylinders * d->sides * TRACK_HEAD + (size_t)sectors * SECTOR_HEAD;
    base = HEADER + heads + 1u;                         /* an empty description */
    f = (uint8_t *)core_alloc_zero(base + data_bytes);
    memcpy(f, "FDI", 3);
    f[3] = d->write_protected ? 1u : 0u;
    core_put_le16(f + 4, (uint16_t)d->cylinders);
    core_put_le16(f + 6, (uint16_t)d->sides);
    core_put_le16(f + 8, (uint16_t)(HEADER + heads));
    core_put_le16(f + 10, (uint16_t)base);
    at = HEADER;
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            size_t offset = 0;
            n = zx_disk_scan(d, c, s, found, ZX_DISK_MOST_SECTORS);
            core_put_le32(f + at, (uint32_t)track_data);
            f[at + 6] = (uint8_t)n;
            at += TRACK_HEAD;
            for (i = 0; i < n; i++, at += SECTOR_HEAD) {
                const ZxDiskFound *x = &found[i];
                size_t length = zx_disk_sector_length(x->size_code);
                f[at] = x->track;
                f[at + 1] = x->side;
                f[at + 2] = x->sector;
                f[at + 3] = x->size_code;
                f[at + 4] = (uint8_t)(((x->flags & ZX_SECTOR_BAD_DATA) ? 0u
                                                                       : crc_flag(x->size_code)) |
                                      ((x->flags & ZX_SECTOR_NO_DATA) ? FLAG_NO_DATA : 0u) |
                                      ((x->flags & ZX_SECTOR_DELETED) ? FLAG_DELETED : 0u));
                core_put_le16(f + at + 5, (uint16_t)offset);
                if (!(x->flags & ZX_SECTOR_NO_DATA)) {
                    zx_disk_read(d, c, s, x->data_at, f + base + track_data + offset, length);
                    offset += length;
                }
            }
            track_data += offset;
        }
    }
    *out = f;
    *size = base + data_bytes;
    return CORE_STATUS_OK;
}
