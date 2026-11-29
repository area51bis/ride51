/*
 * emu/zx/zx_disk_dsk.c - DSK images, standard and extended (see
 * zx_disk_image.h).
 *
 * Both begin with a 256-byte disk header (its signature, the creator, the
 * tracks and sides) and hold each track's 256-byte header ("Track-Info":
 * its gap 3 and filler, then each sector's C, H, R, N, the µPD765's ST1
 * and ST2 for it and, extended, its data's length) followed by the
 * sectors' data, tracks in order (cylinder 0 side 0, cylinder 0 side 1...).
 * The standard format gives every track the same size and every sector
 * 128 << the track's size code; the extended one gives each track its own
 * size (a byte of the disk header per track, x 256, 0: unformatted) and
 * each sector its own length: shorter than 128 << N (what was readable),
 * or several copies of it (weak sectors: the bytes the copies disagree on
 * are weak).
 *
 * Sectors are laid out with the µPD765's IBM layout (an index mark) and
 * the track's gap 3. The status bytes become the sector's conditions:
 * DATA ERROR in ST1 and ST2 a data field's CRC error, in ST1 alone the
 * ID's; CONTROL MARK a deleted mark; MISSING ADDRESS MARK with MISSING
 * DATA MARK (or no data stored) no data field. Saved always as extended:
 * a sector's data as far as the track holds it (a sector longer than
 * what is left of the track, as copy protections make them, stored
 * short), a sector with weak bytes as two copies that differ in them.
 */
#include "emu/zx/zx_disk_image.h"

#include "core/alloc.h"
#include "core/bytes.h"

#include <string.h>

#define HEADER          256u
#define TRACK_HEADER    256u
#define SECTOR_INFO     8u
#define MOST_SECTORS    29u     /* the sector infos a track header holds */
#define STANDARD_SIG    "MV - CPC"
#define EXTENDED_SIG    "EXTENDED CPC DSK File\r\nDisk-Info\r\n"
#define TRACK_SIG       "Track-Info\r\n"
#define CREATOR         "RIDE51"
#define GAP3_DEFAULT    0x52u   /* +3DOS's format */
#define FILLER          0xE5u

/* The µPD765's status bits an image keeps per sector. */
#define ST1_DATA_ERR    0x20u
#define ST1_NO_MARK     0x01u
#define ST2_CONTROL     0x40u
#define ST2_DATA_ERR    0x20u
#define ST2_NO_DATA     0x01u

static uint8_t sector_flags(uint8_t st1, uint8_t st2, size_t stored)
{
    uint8_t flags = 0;
    if ((st1 & ST1_DATA_ERR) && (st2 & ST2_DATA_ERR)) {
        flags |= ZX_SECTOR_BAD_DATA;
    } else if (st1 & ST1_DATA_ERR) {
        flags |= ZX_SECTOR_BAD_ID;
    }
    if (st2 & ST2_CONTROL) {
        flags |= ZX_SECTOR_DELETED;
    }
    if (((st1 & ST1_NO_MARK) && (st2 & ST2_NO_DATA)) || stored == 0) {
        flags |= ZX_SECTOR_NO_DATA;
    }
    return flags;
}

/* A sector's data as stored: one copy, shorter than its size, or weak copies. The data
 * laid out is the first copy; `*weak` (allocated, size bytes) marks where the copies
 * differ. */
static void sector_data(ZxDiskSector *x, const uint8_t *data, size_t stored, uint8_t **weak)
{
    size_t size = zx_disk_sector_length(x->size_code), copies, i, c;
    uint8_t *w;
    x->data = data;
    x->weak = NULL;
    x->length = 0;
    if (stored == size || (x->flags & ZX_SECTOR_NO_DATA)) {
        return;
    }
    copies = stored / size;
    if (copies >= 2u && stored % size == 0) {
        w = *weak = (uint8_t *)core_alloc_zero(size);
        for (c = 1; c < copies; c++) {
            for (i = 0; i < size; i++) {
                w[i] = (uint8_t)(w[i] | (data[c * size + i] != data[i]));
            }
        }
        x->weak = w;
        return;
    }
    x->length = (uint16_t)CORE_MIN(stored, (size_t)ZX_DISK_TRACK_BYTES);
}

/* A track (its header at `t`, `size` bytes in all) as track (c, s). */
static CoreStatus open_track(ZxDisk *d, unsigned c, unsigned s, const uint8_t *t, size_t size,
                             bool extended, CoreError *error)
{
    ZxDiskSector sectors[MOST_SECTORS];
    uint8_t *weak[MOST_SECTORS];
    unsigned count = t[0x15], i;
    size_t at = TRACK_HEADER;
    ZxDiskLayout layout;
    CoreStatus status = CORE_STATUS_OK;
    bool fits;
    if (size < TRACK_HEADER || memcmp(t, TRACK_SIG, 10) != 0) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "DSK: track %u side %u has no Track-Info header", c, s);
    }
    if (count > MOST_SECTORS) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "DSK: track %u side %u has %u sectors", c, s, count);
    }
    layout.gap3 = t[0x16] != 0 ? t[0x16] : GAP3_DEFAULT;
    layout.index_mark = true;
    memset(weak, 0, sizeof weak);
    memset(sectors, 0, sizeof sectors);
    for (i = 0; i < count && status == CORE_STATUS_OK; i++) {
        const uint8_t *info = t + 0x18 + i * SECTOR_INFO;
        ZxDiskSector *x = &sectors[i];
        size_t stored = extended ? core_get_le16(info + 6) : zx_disk_sector_length(t[0x14]);
        memset(x, 0, sizeof *x);
        x->track = info[0];
        x->side = info[1];
        x->sector = info[2];
        x->size_code = info[3];
        if (stored > size - at) {
            status = core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                    "DSK: track %u side %u: sector %u's data is past the "
                                    "track's end", c, s, x->sector);
            break;
        }
        x->flags = sector_flags(info[4], info[5], stored);
        sector_data(x, t + at, stored, &weak[i]);
        at += stored;
    }
    fits = status == CORE_STATUS_OK && zx_disk_format_track(d, c, s, sectors, count, &layout);
    for (i = 0; i < count; i++) {
        core_free(weak[i]);
    }
    if (status == CORE_STATUS_OK && !fits) {
        status = core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                "DSK: track %u side %u's sectors do not fit on a track", c, s);
    }
    return status;
}

CoreStatus zx_disk_open_dsk(ZxDisk *d, const uint8_t *data, size_t size, CoreError *error)
{
    bool extended = size >= HEADER && memcmp(data, EXTENDED_SIG, 8) == 0;
    unsigned cylinders, sides, c, s;
    size_t at = HEADER;
    if (size < HEADER || (!extended && memcmp(data, STANDARD_SIG, 8) != 0)) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR, "DSK: not a DSK image");
    }
    cylinders = data[0x30];
    sides = data[0x31];
    if (cylinders == 0 || cylinders > ZX_DISK_MAX_CYLINDERS || sides == 0 || sides > 2u) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "DSK: %u tracks of %u sides (at most %u of 2)", cylinders, sides,
                              ZX_DISK_MAX_CYLINDERS);
    }
    zx_disk_create(d, cylinders, sides);
    for (c = 0; c < cylinders; c++) {
        for (s = 0; s < sides; s++) {
            size_t track = extended ? (size_t)data[0x34 + c * sides + s] * 256u
                                    : core_get_le16(data + 0x32);
            CoreStatus status;
            if (track == 0) {
                continue;                                      /* unformatted */
            }
            if (track > size - at) {
                return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                                      "DSK: track %u side %u is cut", c, s);
            }
            status = open_track(d, c, s, data + at, track, extended, error);
            if (status != CORE_STATUS_OK) {
                return status;
            }
            at += track;
        }
    }
    d->cylinders = cylinders;
    d->sides = sides;
    return CORE_STATUS_OK;
}

/* ---- Saving ---------------------------------------------------------------------------- */

#define ID_LEAD 16u   /* 12 bytes 00h, A1 A1 A1 FE before an ID's fields */

/* The bytes of sector `i`'s data an image keeps: 128 << N, or (a sector longer than its
 * room, as copy protections make them) up to the next sector's ID or the track's end, its
 * CRC's two bytes left out. */
static size_t data_length(const ZxDiskFound *found, unsigned count, unsigned i)
{
    const ZxDiskFound *f = &found[i];
    size_t end = i + 1u < count ? found[i + 1].id_at - ID_LEAD : ZX_DISK_TRACK_BYTES;
    size_t room = end > f->data_at + 2u ? end - f->data_at - 2u : 0u;
    if (f->flags & ZX_SECTOR_NO_DATA) {
        return 0;
    }
    return CORE_MIN(zx_disk_sector_length(f->size_code), room);
}

/* A track's sectors as found (zx_disk_scan). */
typedef struct Track {
    const ZxDisk *d;
    unsigned      c, s, count;
    ZxDiskFound   found[ZX_DISK_MOST_SECTORS];
} Track;

/* Whether any of sector `i`'s data bytes is weak. */
static bool has_weak(const Track *t, unsigned i)
{
    size_t b, length = data_length(t->found, t->count, i);
    for (b = 0; b < length; b++) {
        if (zx_disk_weak(t->d, t->c, t->s, (unsigned)(t->found[i].data_at + b))) {
            return true;
        }
    }
    return false;
}

/* The bytes stored for sector `i`: its data, twice with weak bytes. */
static size_t stored_length(const Track *t, unsigned i)
{
    return data_length(t->found, t->count, i) * (has_weak(t, i) ? 2u : 1u);
}

/* Sector `i`'s data at `out`: the bytes, then (weak) a copy with its weak bytes inverted. */
static void store_data(const Track *t, unsigned i, uint8_t *out)
{
    const ZxDisk *d = t->d;
    const ZxDiskFound *f = &t->found[i];
    unsigned c = t->c, s = t->s;
    size_t length = data_length(t->found, t->count, i), b;
    zx_disk_read(d, c, s, f->data_at, out, length);
    if (!has_weak(t, i)) {
        return;
    }
    for (b = 0; b < length; b++) {
        bool weak = zx_disk_weak(d, c, s, (unsigned)(f->data_at + b));
        out[length + b] = (uint8_t)(out[b] ^ (weak ? 0xFFu : 0x00u));
    }
}

/* Gap 3 as the track has it: the 4Eh bytes after the first sector's CRC. */
static uint8_t track_gap3(const Track *t)
{
    uint8_t byte;
    unsigned at, gap = 0;
    if (t->count == 0 || (t->found[0].flags & ZX_SECTOR_NO_DATA)) {
        return GAP3_DEFAULT;
    }
    at = (unsigned)(t->found[0].data_at + data_length(t->found, t->count, 0) + 2u);
    zx_disk_read(t->d, t->c, t->s, at, &byte, 1);
    while (byte == 0x4Eu && gap < 255u) {
        gap++;
        zx_disk_read(t->d, t->c, t->s, at + gap, &byte, 1);
    }
    return (uint8_t)(gap != 0 ? gap : GAP3_DEFAULT);
}

/* Track (c, s) as an extended DSK's track at `out` (NULL: only its size); 0 unformatted. */
static size_t save_track(const ZxDisk *d, unsigned c, unsigned s, uint8_t *out)
{
    Track t;
    unsigned i;
    size_t at = TRACK_HEADER;
    t.d = d;
    t.c = c;
    t.s = s;
    t.count = zx_disk_scan(d, c, s, t.found, MOST_SECTORS);
    if (t.count == 0) {
        return 0;
    }
    for (i = 0; i < t.count; i++) {
        at += stored_length(&t, i);
    }
    at = (at + 255u) / 256u * 256u;
    if (out == NULL) {
        return at;
    }
    memset(out, 0, at);
    memcpy(out, TRACK_SIG, 12);
    out[0x10] = (uint8_t)c;
    out[0x11] = (uint8_t)s;
    out[0x14] = t.found[0].size_code;
    out[0x15] = (uint8_t)t.count;
    out[0x16] = track_gap3(&t);
    out[0x17] = FILLER;
    at = TRACK_HEADER;
    for (i = 0; i < t.count; i++) {
        const ZxDiskFound *f = &t.found[i];
        uint8_t *info = out + 0x18 + i * SECTOR_INFO;
        size_t length = stored_length(&t, i);
        info[0] = f->track;
        info[1] = f->side;
        info[2] = f->sector;
        info[3] = f->size_code;
        info[4] = (uint8_t)(((f->flags & (ZX_SECTOR_BAD_DATA | ZX_SECTOR_BAD_ID)) ? ST1_DATA_ERR
                                                                                  : 0u) |
                            ((f->flags & ZX_SECTOR_NO_DATA) ? ST1_NO_MARK : 0u));
        info[5] = (uint8_t)(((f->flags & ZX_SECTOR_BAD_DATA) ? ST2_DATA_ERR : 0u) |
                            ((f->flags & ZX_SECTOR_DELETED) ? ST2_CONTROL : 0u) |
                            ((f->flags & ZX_SECTOR_NO_DATA) ? ST2_NO_DATA : 0u));
        core_put_le16(info + 6, (uint16_t)length);
        store_data(&t, i, out + at);
        at += length;
    }
    return (at + 255u) / 256u * 256u;
}

CoreStatus zx_disk_save_dsk(const ZxDisk *d, uint8_t **out, size_t *size, CoreError *error)
{
    size_t total = HEADER, at = HEADER;
    unsigned c, s;
    uint8_t *dsk;
    if (d->cylinders * d->sides > 256u - 0x34u) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED, "DSK: %u tracks of %u sides",
                              d->cylinders, d->sides);
    }
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            size_t track = save_track(d, c, s, NULL);
            if (track > 255u * 256u) {
                return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                      "DSK: track %u side %u is too long", c, s);
            }
            total += track;
        }
    }
    dsk = (uint8_t *)core_alloc_zero(total);
    memcpy(dsk, EXTENDED_SIG, strlen(EXTENDED_SIG));
    memcpy(dsk + 0x22, CREATOR, strlen(CREATOR));
    dsk[0x30] = (uint8_t)d->cylinders;
    dsk[0x31] = (uint8_t)d->sides;
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            size_t track = save_track(d, c, s, dsk + at);
            dsk[0x34 + c * d->sides + s] = (uint8_t)(track / 256u);
            at += track;
        }
    }
    *out = dsk;
    *size = total;
    return CORE_STATUS_OK;
}
