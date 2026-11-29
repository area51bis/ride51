/*
 * emu/zx/zx_disk.c - A floppy disk as its tracks' bytes (see zx_disk.h).
 */
#include "emu/zx/zx_disk.h"

#include "core/alloc.h"

#include <string.h>

#define GAP_BYTE      0x4Eu
#define SYNC_BYTE     0xA1u
#define INDEX_SYNC    0xC2u   /* the index mark's sync, with a missing clock */
#define INDEX_MARK    0xFCu
#define POST_INDEX    10u     /* 4Eh after the index (TR-DOS's format) */
#define GAP4A         80u     /* the IBM format's: 4Eh before the index mark */
#define GAP1          50u     /*                   4Eh after it */
#define GAP2          22u     /* 4Eh between an ID and its data */
#define SYNC_ZEROS    12u     /* 00h before each A1 A1 A1 */
#define DATA_WITHIN   43u     /* the WD1793 finds a data mark this close to its ID */

/* Every track a drive reaches is kept, formatted or not: a disk grows as
 * it is formatted past its image's tracks or on its other side. */
#define ALL_TRACKS ((size_t)ZX_DISK_MAX_CYLINDERS * 2u)

static size_t track_offset(unsigned cylinder, unsigned side)
{
    return ((size_t)cylinder * 2u + side) * ZX_DISK_TRACK_BYTES;
}

void zx_disk_create(ZxDisk *d, unsigned cylinders, unsigned sides)
{
    size_t bytes = ALL_TRACKS * ZX_DISK_TRACK_BYTES;
    memset(d, 0, sizeof *d);
    d->cylinders = cylinders;
    d->sides = sides;
    d->bytes = (uint8_t *)core_alloc(bytes);
    d->clockless = (uint8_t *)core_alloc_zero((bytes + 7u) / 8u);
    memset(d->bytes, GAP_BYTE, bytes);
}

void zx_disk_free(ZxDisk *d)
{
    core_free(d->bytes);
    core_free(d->clockless);
    core_free(d->weak);
    memset(d, 0, sizeof *d);
}

uint8_t *zx_disk_track(const ZxDisk *d, unsigned cylinder, unsigned side)
{
    if (d->bytes == NULL || cylinder >= ZX_DISK_MAX_CYLINDERS || side >= 2u) {
        return NULL;
    }
    return d->bytes + track_offset(cylinder, side);
}

bool zx_disk_clockless(const ZxDisk *d, unsigned cylinder, unsigned side, unsigned at)
{
    size_t bit = track_offset(cylinder, side) + at;
    return (d->clockless[bit >> 3] >> (bit & 7u)) & 1u;
}

void zx_disk_write(ZxDisk *d, unsigned cylinder, unsigned side, unsigned at, uint8_t value,
                   bool clockless)
{
    size_t bit = track_offset(cylinder, side) + at;
    d->bytes[bit] = value;
    d->cylinders = CORE_MAX(d->cylinders, cylinder + 1u);
    d->sides = CORE_MAX(d->sides, side + 1u);
    if (clockless) {
        d->clockless[bit >> 3] |= (uint8_t)(1u << (bit & 7u));
    } else {
        d->clockless[bit >> 3] &= (uint8_t)~(1u << (bit & 7u));
    }
    if (d->weak != NULL) {
        d->weak[bit >> 3] &= (uint8_t)~(1u << (bit & 7u));     /* written anew: firm */
    }
    d->modified = true;
}

bool zx_disk_weak(const ZxDisk *d, unsigned cylinder, unsigned side, unsigned at)
{
    size_t bit = track_offset(cylinder, side) + at;
    return d->weak != NULL && ((d->weak[bit >> 3] >> (bit & 7u)) & 1u);
}

void zx_disk_set_weak(ZxDisk *d, unsigned cylinder, unsigned side, unsigned at)
{
    size_t bit = track_offset(cylinder, side) + at;
    if (d->weak == NULL) {
        d->weak = (uint8_t *)core_alloc_zero((ALL_TRACKS * ZX_DISK_TRACK_BYTES + 7u) / 8u);
    }
    d->weak[bit >> 3] |= (uint8_t)(1u << (bit & 7u));
}

uint8_t zx_disk_head_read(ZxDisk *d, unsigned cylinder, unsigned side, unsigned at)
{
    const uint8_t *track = zx_disk_track(d, cylinder, side);
    uint8_t value;
    if (track == NULL) {
        return GAP_BYTE;
    }
    value = track[at];
    if (zx_disk_weak(d, cylinder, side, at)) {
        /* a weak cell reads as the flux happens to fall: another value each time */
        d->weak_reads = d->weak_reads * 1103515245u + 12345u;
        value ^= (uint8_t)(d->weak_reads >> 16);
    }
    return value;
}

uint16_t zx_disk_crc(uint16_t crc, uint8_t byte)
{
    unsigned i;
    crc ^= (uint16_t)(byte << 8);
    for (i = 0; i < 8; i++) {
        crc = (uint16_t)((crc & 0x8000u) ? ((unsigned)crc << 1) ^ 0x1021u : (unsigned)crc << 1);
    }
    return crc;
}

/* Writes a track's bytes in order, the CRC as it goes. */
typedef struct TrackWriter {
    ZxDisk  *disk;
    unsigned cylinder, side, at;
    uint16_t crc;
    bool     full;
} TrackWriter;

static void put(TrackWriter *w, uint8_t value, unsigned count, bool clockless)
{
    while (count-- > 0) {
        if (w->at >= ZX_DISK_TRACK_BYTES) {
            w->full = true;
            return;
        }
        zx_disk_write(w->disk, w->cylinder, w->side, w->at++, value, clockless);
        w->crc = zx_disk_crc(w->crc, value);
    }
}

/* 12 bytes 00h, A1 A1 A1 (the CRC starts there) and the mark. */
static void put_mark(TrackWriter *w, uint8_t mark)
{
    put(w, 0x00, SYNC_ZEROS, false);
    w->crc = 0xFFFFu;
    put(w, SYNC_BYTE, 3, true);
    put(w, mark, 1, false);
}

static void put_crc(TrackWriter *w)
{
    uint16_t crc = w->crc;
    put(w, (uint8_t)(crc >> 8), 1, false);
    put(w, (uint8_t)crc, 1, false);
}

/* A sector's data bytes as formatted. */
static size_t data_length(const ZxDiskSector *s)
{
    return s->length != 0 ? s->length : zx_disk_sector_length(s->size_code);
}

/* The bytes after the index before the first sector. */
static size_t preamble_bytes(bool index_mark)
{
    return index_mark ? GAP4A + SYNC_ZEROS + 4u + GAP1 : POST_INDEX;
}

/* The bytes a track of `count` sectors takes with gap 3 `gap3`. */
static size_t track_bytes(const ZxDiskSector *sectors, unsigned count, unsigned gap3,
                          bool index_mark)
{
    size_t total = preamble_bytes(index_mark);
    unsigned i;
    for (i = 0; i < count; i++) {
        total += SYNC_ZEROS + 4u + 4u + 2u + GAP2;
        if (!(sectors[i].flags & ZX_SECTOR_NO_DATA)) {
            total += SYNC_ZEROS + 4u + data_length(&sectors[i]) + 2u;
        }
        total += gap3;
    }
    return total;
}

/* The CRC so far, made wrong when `bad`. */
static void put_crc_as(TrackWriter *w, bool bad)
{
    if (bad) {
        w->crc ^= 0xFFFFu;
    }
    put_crc(w);
}

bool zx_disk_format_track(ZxDisk *d, unsigned cylinder, unsigned side,
                          const ZxDiskSector *sectors, unsigned count, const ZxDiskLayout *layout)
{
    TrackWriter w;
    unsigned i, gap3 = layout->gap3;
    bool index_mark = layout->index_mark;
    while (gap3 > 1u && track_bytes(sectors, count, gap3, index_mark) > ZX_DISK_TRACK_BYTES) {
        gap3--;
    }
    if (track_bytes(sectors, count, gap3, index_mark) > ZX_DISK_TRACK_BYTES) {
        return false;
    }
    memset(&w, 0, sizeof w);
    w.disk = d;
    w.cylinder = cylinder;
    w.side = side;
    if (index_mark) {
        put(&w, GAP_BYTE, GAP4A, false);
        put(&w, 0x00, SYNC_ZEROS, false);
        put(&w, INDEX_SYNC, 3, true);
        put(&w, INDEX_MARK, 1, false);
        put(&w, GAP_BYTE, GAP1, false);
    } else {
        put(&w, GAP_BYTE, POST_INDEX, false);
    }
    for (i = 0; i < count; i++) {
        const ZxDiskSector *s = &sectors[i];
        size_t size = data_length(s), b;
        put_mark(&w, ZX_DISK_MARK_ID);
        put(&w, s->track, 1, false);
        put(&w, s->side, 1, false);
        put(&w, s->sector, 1, false);
        put(&w, s->size_code, 1, false);
        put_crc_as(&w, (s->flags & ZX_SECTOR_BAD_ID) != 0);
        put(&w, GAP_BYTE, GAP2, false);
        if (!(s->flags & ZX_SECTOR_NO_DATA)) {
            put_mark(&w, (s->flags & ZX_SECTOR_DELETED) ? ZX_DISK_MARK_DELETED
                                                         : ZX_DISK_MARK_DATA);
            for (b = 0; b < size; b++) {
                put(&w, s->data[b], 1, false);
                if (s->weak != NULL && s->weak[b] && !w.full) {
                    zx_disk_set_weak(d, cylinder, side, w.at - 1u);   /* written: then weak */
                }
            }
            put_crc_as(&w, (s->flags & ZX_SECTOR_BAD_DATA) != 0);
        }
        put(&w, GAP_BYTE, gap3, false);
    }
    put(&w, GAP_BYTE, ZX_DISK_TRACK_BYTES - w.at, false);
    return true;
}

long zx_disk_find_mark(const ZxDisk *d, unsigned cylinder, unsigned side, unsigned from,
                       unsigned within, uint8_t *mark)
{
    const uint8_t *track = zx_disk_track(d, cylinder, side);
    unsigned run = 0, i;
    if (track == NULL) {
        return -1;
    }
    for (i = 0; i < within; i++) {
        unsigned at = (from + i) % ZX_DISK_TRACK_BYTES;
        if (run >= 3) {
            *mark = track[at];
            return (long)i + 1;
        }
        run = track[at] == SYNC_BYTE && zx_disk_clockless(d, cylinder, side, at) ? run + 1 : 0;
    }
    return -1;
}

void zx_disk_read(const ZxDisk *d, unsigned cylinder, unsigned side, unsigned at,
                  uint8_t *out, size_t length)
{
    const uint8_t *track = zx_disk_track(d, cylinder, side);
    size_t i;
    for (i = 0; i < length; i++) {
        out[i] = track != NULL ? track[(at + i) % ZX_DISK_TRACK_BYTES] : GAP_BYTE;
    }
}

/* The CRC of a field: A1 A1 A1, its mark, `length` bytes from `at`. */
static uint16_t field_crc(const ZxDisk *d, unsigned c, unsigned s, uint8_t mark, unsigned at,
                          size_t length)
{
    const uint8_t *track = zx_disk_track(d, c, s);
    uint16_t crc = zx_disk_crc(ZX_DISK_CRC_AFTER_SYNC, mark);
    size_t i;
    for (i = 0; i < length; i++) {
        crc = zx_disk_crc(crc, track[(at + i) % ZX_DISK_TRACK_BYTES]);
    }
    return crc;
}

static uint16_t stored_crc(const ZxDisk *d, unsigned c, unsigned s, unsigned at)
{
    uint8_t b[2];
    zx_disk_read(d, c, s, at, b, 2);
    return (uint16_t)((b[0] << 8) | b[1]);
}

unsigned zx_disk_scan(const ZxDisk *d, unsigned c, unsigned s, ZxDiskFound *out,
                      unsigned most)
{
    unsigned count = 0, at = 0;
    uint8_t mark;
    long found;
    if (zx_disk_track(d, c, s) == NULL) {
        return 0;
    }
    while (count < most && at < ZX_DISK_TRACK_BYTES &&
           (found = zx_disk_find_mark(d, c, s, at, ZX_DISK_TRACK_BYTES - at, &mark)) > 0) {
        ZxDiskFound *f = &out[count];
        uint8_t id[4];
        at += (unsigned)found;
        if (mark != ZX_DISK_MARK_ID) {
            continue;
        }
        zx_disk_read(d, c, s, at, id, 4);
        f->track = id[0];
        f->side = id[1];
        f->sector = id[2];
        f->size_code = id[3];
        f->id_at = at;
        f->data_at = 0;
        f->flags = field_crc(d, c, s, ZX_DISK_MARK_ID, at, 4) != stored_crc(d, c, s, at + 4u)
                       ? ZX_SECTOR_BAD_ID : 0u;
        found = zx_disk_find_mark(d, c, s, at + 6u, DATA_WITHIN, &mark);
        if (found < 0 || (mark & 0xFCu) != 0xF8u) {
            f->flags |= ZX_SECTOR_NO_DATA;
        } else {
            size_t length = zx_disk_sector_length(f->size_code);
            f->data_at = (at + 6u + (unsigned)found) % ZX_DISK_TRACK_BYTES;
            f->flags |= mark == ZX_DISK_MARK_DATA || mark == 0xFAu ? 0u : ZX_SECTOR_DELETED;
            if (field_crc(d, c, s, mark, f->data_at, length) !=
                stored_crc(d, c, s, (unsigned)((f->data_at + length) % ZX_DISK_TRACK_BYTES))) {
                f->flags |= ZX_SECTOR_BAD_DATA;
            }
        }
        count++;
    }
    return count;
}
