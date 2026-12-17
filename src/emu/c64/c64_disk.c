/*
 * emu/c64/c64_disk.c - A 1541's disk as GCR tracks (see c64_disk.h).
 */
#include "emu/c64/c64_disk.h"

#include "core/alloc.h"

#include <string.h>

#define D64_35      174848u    /* 683 sectors */
#define D64_40      196608u    /* 768 */
#define SYNC_BYTES  5u
#define HEADER_GAP  9u
#define HEADER_GCR  10u        /* 8 bytes */
#define DATA_GCR    325u       /* 260 bytes */
#define SYNC_ONES   10u        /* 1s in a row that make a SYNC */
#define DATA_NEAR   (500u * 8u) /* a data block's SYNC within these bits of its header */

/* The zones, by density 0-3: their tracks' bytes. */
static const uint32_t ZONE_BYTES[4] = { 6250, 6666, 7142, 7692 };

/* A nibble as its GCR group of five bits, and back (0xFF: not a group). */
static const uint8_t GCR[16] = {
    0x0A, 0x0B, 0x12, 0x13, 0x0E, 0x0F, 0x16, 0x17,
    0x09, 0x19, 0x1A, 0x1B, 0x0D, 0x1D, 0x1E, 0x15,
};
#define XX 0xFFu
static const uint8_t NIBBLE[32] = {
    XX, XX, XX, XX, XX, XX, XX, XX, XX, 0x8, 0x0, 0x1, XX, 0xC, 0x4, 0x5,
    XX, XX, 0x2, 0x3, XX, 0xF, 0x6, 0x7, XX, 0x9, 0xA, 0xB, XX, 0xD, 0xE, XX,
};
#undef XX

/* The faults a D64's error byte names: the DOS's own codes (its error numbers: 02h is 20). */
enum {
    FAULT_NO_HEADER = 0x01,   /* 20: the header's 08h another byte */
    FAULT_NO_SYNC   = 0x02,   /* 21: no SYNC before the sector's blocks */
    FAULT_NO_DATA   = 0x04,   /* 22: the data block's 07h another byte */
    FAULT_DATA_SUM  = 0x08,   /* 23: the data's checksum wrong */
    FAULT_BAD_GCR   = 0x10,   /* 24: the data block not GCR */
    FAULT_HEAD_SUM  = 0x20,   /* 27: the header's checksum wrong */
    FAULT_ID        = 0x40    /* 29: another disk's ID */
};
static const struct { uint8_t code, faults; } FAULTS[] = {
    { 0x02, FAULT_NO_HEADER }, { 0x03, FAULT_NO_SYNC }, { 0x04, FAULT_NO_DATA },
    { 0x05, FAULT_DATA_SUM }, { 0x06, FAULT_BAD_GCR }, { 0x09, FAULT_HEAD_SUM },
    { 0x0B, FAULT_ID },
};
#define ERROR_NONE      0x01u     /* 00: read */
#define ERROR_NO_HEADER 0x02u
#define ERROR_NO_SYNC   0x03u

unsigned c64_disk_sectors(unsigned track)
{
    return track == 0 || track > 40u ? 0u : track <= 17u ? 21u : track <= 24u ? 19u
                                          : track <= 30u ? 18u : 17u;
}

unsigned c64_disk_density(unsigned track)
{
    return track <= 17u ? 3u : track <= 24u ? 2u : track <= 30u ? 1u : 0u;
}

uint32_t c64_disk_ring_bytes(unsigned half_track)
{
    return ZONE_BYTES[c64_disk_density(half_track / 2u + 1u)];
}

uint8_t *c64_disk_ring_written(C64Disk *d, unsigned half_track)
{
    if (d->gcr[half_track] == NULL) {
        d->bytes[half_track] = c64_disk_ring_bytes(half_track);
        d->gcr[half_track] = (uint8_t *)core_alloc_zero(d->bytes[half_track]);
    }
    d->modified = true;
    return d->gcr[half_track];
}

/* Track `track`'s first sector's index in a D64. */
static unsigned first_sector(unsigned track)
{
    unsigned t, n = 0;
    for (t = 1; t < track; t++) {
        n += c64_disk_sectors(t);
    }
    return n;
}

/* ---- GCR -------------------------------------------------------------------------- */

/* `n` bytes (a multiple of 4) as GCR at `out` (n / 4 * 5 bytes). */
static void encode(const uint8_t *in, size_t n, uint8_t *out)
{
    size_t i;
    for (i = 0; i < n; i += 4u) {
        uint64_t bits = 0;
        unsigned k;
        for (k = 0; k < 4u; k++) {
            bits = bits << 10 | (uint64_t)GCR[in[i + k] >> 4] << 5 | GCR[in[i + k] & 15u];
        }
        for (k = 0; k < 5u; k++) {
            *out++ = (uint8_t)(bits >> (32u - 8u * k));
        }
    }
}

/* ---- Tracks written ------------------------------------------------------------- */

typedef struct Writer {
    uint8_t *at, *end;
} Writer;

static void put(Writer *w, const uint8_t *bytes, size_t n)
{
    n = CORE_MIN(n, (size_t)(w->end - w->at));
    memcpy(w->at, bytes, n);
    w->at += n;
}

static void fill(Writer *w, uint8_t value, size_t n)
{
    n = CORE_MIN(n, (size_t)(w->end - w->at));
    memset(w->at, value, n);
    w->at += n;
}

static uint8_t faults_of(uint8_t code)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(FAULTS); i++) {
        if (FAULTS[i].code == code) {
            return FAULTS[i].faults;
        }
    }
    return 0;
}

/* Track `track` formatted from its sectors in the image (`errors`: their error bytes, or
 * NULL), as the DOS writes them. */
static void format_track(C64Disk *d, unsigned track, const uint8_t *errors)
{
    unsigned h = (track - 1u) * 2u, n = c64_disk_sectors(track), s;
    uint32_t size = ZONE_BYTES[c64_disk_density(track)];
    uint32_t gap = (size - n * (SYNC_BYTES * 2u + HEADER_GCR + HEADER_GAP + DATA_GCR)) / n;
    const uint8_t *sector = d->image + first_sector(track) * C64_DISK_SECTOR;
    Writer w;
    d->gcr[h] = (uint8_t *)core_alloc(size);
    d->bytes[h] = size;
    w.at = d->gcr[h];
    w.end = w.at + size;
    for (s = 0; s < n; s++, sector += C64_DISK_SECTOR) {
        uint8_t faults = errors != NULL ? faults_of(errors[first_sector(track) + s]) : 0u;
        uint8_t header[8], data[260], gcr[DATA_GCR], sum = 0;
        unsigned i;
        header[0] = (faults & FAULT_NO_HEADER) ? 0x00u : 0x08u;
        header[2] = (uint8_t)s;
        header[3] = (uint8_t)track;
        header[4] = (uint8_t)(d->id[1] ^ ((faults & FAULT_ID) ? 0xFFu : 0u));
        header[5] = (uint8_t)(d->id[0] ^ ((faults & FAULT_ID) ? 0xFFu : 0u));
        header[1] = (uint8_t)(header[2] ^ header[3] ^ header[4] ^ header[5]
                              ^ ((faults & FAULT_HEAD_SUM) ? 0xFFu : 0u));
        header[6] = header[7] = 0x0F;
        data[0] = (faults & FAULT_NO_DATA) ? 0x00u : 0x07u;
        for (i = 0; i < C64_DISK_SECTOR; i++) {
            data[1 + i] = sector[i];
            sum ^= sector[i];
        }
        data[257] = (uint8_t)(sum ^ ((faults & FAULT_DATA_SUM) ? 0xFFu : 0u));
        data[258] = data[259] = 0;
        fill(&w, (faults & FAULT_NO_SYNC) ? 0x55u : 0xFFu, SYNC_BYTES);
        encode(header, sizeof header, gcr);
        put(&w, gcr, HEADER_GCR);
        fill(&w, 0x55, HEADER_GAP);
        fill(&w, (faults & FAULT_NO_SYNC) ? 0x55u : 0xFFu, SYNC_BYTES);
        encode(data, sizeof data, gcr);
        if (faults & FAULT_BAD_GCR) {
            memset(gcr + 1, 0, 4);
        }
        put(&w, gcr, DATA_GCR);
        fill(&w, 0x55, gap);
    }
    fill(&w, 0x55, (size_t)(w.end - w.at));
}

bool c64_disk_open(C64Disk *d, const uint8_t *data, size_t size, CoreError *err)
{
    static const struct { size_t size; unsigned tracks; bool errors; } SIZES[] = {
        { D64_35, 35, false }, { D64_35 + 683u, 35, true },
        { D64_40, 40, false }, { D64_40 + 768u, 40, true },
    };
    size_t i, image;
    unsigned track;
    memset(d, 0, sizeof *d);
    if (data == NULL) {
        d->image = (uint8_t *)core_alloc_zero(D64_35);
        d->image_tracks = 35;
        memset(d->errors, ERROR_NO_SYNC, sizeof d->errors);
        d->loaded = true;
        return true;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(SIZES) && SIZES[i].size != size; i++) {
    }
    if (i == CORE_ARRAY_COUNT(SIZES)) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR,
                       "not a D64 (%zu bytes: 174848 or 196608, with their error bytes or not)",
                       size);
        return false;
    }
    d->image_tracks = SIZES[i].tracks;
    image = d->image_tracks == 35u ? D64_35 : D64_40;
    d->image = (uint8_t *)core_alloc(image);
    memcpy(d->image, data, image);
    if (SIZES[i].errors) {
        memcpy(d->errors, data + image, size - image);
    }
    d->id[0] = d->image[first_sector(18) * C64_DISK_SECTOR + 0xA2];
    d->id[1] = d->image[first_sector(18) * C64_DISK_SECTOR + 0xA3];
    for (track = 1; track <= d->image_tracks; track++) {
        format_track(d, track, SIZES[i].errors ? data + image : NULL);
    }
    d->loaded = true;
    return true;
}

void c64_disk_close(C64Disk *d)
{
    unsigned h;
    for (h = 0; h < C64_DISK_HALF_TRACKS; h++) {
        core_free(d->gcr[h]);
    }
    core_free(d->image);
    memset(d, 0, sizeof *d);
}

/* ---- Tracks read ---------------------------------------------------------------- */

typedef struct Reader {
    const uint8_t *gcr;
    uint32_t       bits;     /* the ring's */
    uint32_t       at;       /* the next bit, from the start of the scan (not wrapped) */
} Reader;

static unsigned bit_at(const Reader *r, uint32_t at)
{
    at %= r->bits;
    return (r->gcr[at >> 3] >> (7u - (at & 7u))) & 1u;
}

/* To the first bit after the next SYNC, at most `limit` bits on: false if none. */
static bool next_sync(Reader *r, uint32_t limit)
{
    uint32_t end = r->at + limit;
    unsigned ones = 0;
    while (r->at < end) {
        unsigned b = bit_at(r, r->at++);
        if (b) {
            ones++;
        } else if (ones >= SYNC_ONES) {
            r->at--;
            return true;
        } else {
            ones = 0;
        }
    }
    return false;
}

/* `n` GCR bytes (a multiple of 5) decoded into n / 5 * 4 bytes: false if one is not GCR. */
static bool read_gcr(Reader *r, size_t n, uint8_t *out)
{
    size_t i;
    bool ok = true;
    for (i = 0; i < n * 8u / 5u; i++) {
        unsigned k, group = 0;
        uint8_t nibble;
        for (k = 0; k < 5u; k++) {
            group = group << 1 | bit_at(r, r->at++);
        }
        nibble = NIBBLE[group];
        ok = ok && nibble != 0xFFu;
        if ((i & 1u) == 0) {
            out[i / 2u] = (uint8_t)(nibble << 4);
        } else {
            out[i / 2u] |= (uint8_t)(nibble & 15u);
        }
    }
    return ok;
}

/* Track `track`'s sectors read in one turn (and a bit): each found (its header, then its
 * data block with a right checksum) into `out` (C64_DISK_SECTOR bytes each), only `want`'s
 * if it is not ALL_SECTORS. The sectors found, a bit each. */
#define ALL_SECTORS 0xFFu
static uint32_t scan_track(const C64Disk *d, unsigned track, unsigned want, uint8_t *out)
{
    unsigned h = (track - 1u) * 2u;
    uint32_t found = 0;
    Reader r;
    if (track == 0 || track > C64_DISK_TRACKS || d->gcr[h] == NULL) {
        return 0;
    }
    r.gcr = d->gcr[h];
    r.bits = d->bytes[h] * 8u;
    r.at = 0;
    while (r.at < r.bits + DATA_NEAR && next_sync(&r, r.bits + DATA_NEAR - r.at)) {
        uint8_t header[8], data[260], sum = 0;
        unsigned i, s;
        Reader block;
        if (!read_gcr(&r, HEADER_GCR, header) || header[0] != 0x08u || header[3] != track
            || (header[1] ^ header[2] ^ header[3] ^ header[4] ^ header[5]) != 0
            || header[2] >= 32u || (want != ALL_SECTORS && header[2] != want)) {
            continue;
        }
        s = header[2];
        block = r;
        if (!next_sync(&block, DATA_NEAR) || !read_gcr(&block, DATA_GCR, data)
            || data[0] != 0x07u) {
            continue;
        }
        for (i = 0; i < C64_DISK_SECTOR; i++) {
            sum ^= data[1 + i];
        }
        if (sum == data[257] && s < c64_disk_sectors(track)) {
            memcpy(out + (want == ALL_SECTORS ? s * C64_DISK_SECTOR : 0u), data + 1,
                   C64_DISK_SECTOR);
            found |= 1u << s;
            if (want != ALL_SECTORS) {
                break;
            }
        }
    }
    return found;
}

bool c64_disk_read_sector(const C64Disk *d, unsigned track, unsigned sector,
                          uint8_t out[C64_DISK_SECTOR])
{
    return scan_track(d, track, sector, out) != 0;
}

void c64_disk_image(const C64Disk *d, uint8_t **out, size_t *size)
{
    unsigned tracks = d->image_tracks, track, s;
    uint8_t sectors[21 * C64_DISK_SECTOR], errors[C64_DISK_MAX_SECTORS];
    size_t bytes;
    bool unread = false;
    for (track = 36; track <= 40u && tracks == 35u; track++) {
        if (scan_track(d, track, ALL_SECTORS, sectors) != 0) {
            tracks = 40;
        }
    }
    bytes = tracks == 35u ? D64_35 : D64_40;
    *out = (uint8_t *)core_alloc_zero(bytes + bytes / C64_DISK_SECTOR);
    memcpy(*out, d->image, d->image_tracks == 35u ? D64_35 : D64_40);
    for (track = 1; track <= tracks; track++) {
        unsigned first = first_sector(track);
        uint8_t *at = *out + first * C64_DISK_SECTOR;
        uint32_t found = scan_track(d, track, ALL_SECTORS, sectors);
        for (s = 0; s < c64_disk_sectors(track); s++, at += C64_DISK_SECTOR) {
            if ((found >> s) & 1u) {
                memcpy(at, sectors + s * C64_DISK_SECTOR, C64_DISK_SECTOR);
                errors[first + s] = ERROR_NONE;
            } else {
                errors[first + s] = d->errors[first + s] > ERROR_NONE ? d->errors[first + s]
                                    : found != 0 ? ERROR_NO_HEADER : ERROR_NO_SYNC;
                unread = true;
            }
        }
    }
    *size = bytes;
    if (unread) {
        memcpy(*out + bytes, errors, bytes / C64_DISK_SECTOR);
        *size += bytes / C64_DISK_SECTOR;
    }
}

/* ---- Files ---------------------------------------------------------------------- */

#define DIR_TRACK   18u
#define DIR_ENTRY   32u
#define TYPE_PRG    0x82u        /* closed (bit 7), PRG (2) */
#define NAME_PAD    0xA0u
#define MAX_SECTORS 768u         /* a chain longer loops */

/* Whether a directory entry's 16-byte `entry` name matches `pattern` (DOS's rules). */
static bool name_matches(const uint8_t *entry, const uint8_t *pattern, size_t length)
{
    size_t i;
    for (i = 0; i < 16u; i++) {
        if (i < length && pattern[i] == '*') {
            return true;
        }
        if (i == length) {
            return entry[i] == NAME_PAD;
        }
        if (entry[i] == NAME_PAD || (pattern[i] != '?' && pattern[i] != entry[i])) {
            return false;
        }
    }
    return length == 16u;
}

bool c64_disk_find_program(const C64Disk *d, const uint8_t *name, size_t length,
                           uint8_t **bytes, size_t *size)
{
    uint8_t sector[C64_DISK_SECTOR];
    unsigned track = DIR_TRACK, s = 1, n, i;
    const uint8_t *colon = (const uint8_t *)memchr(name, ':', length);
    const uint8_t *comma;
    if (colon != NULL) {
        length -= (size_t)(colon + 1 - name);
        name = colon + 1;
    }
    comma = (const uint8_t *)memchr(name, ',', length);
    if (comma != NULL) {
        length = (size_t)(comma - name);
    }
    for (n = 0; track != 0 && n < MAX_SECTORS; n++) {
        if (!c64_disk_read_sector(d, track, s, sector)) {
            return false;
        }
        for (i = 0; i < 8u; i++) {
            const uint8_t *entry = sector + i * DIR_ENTRY;
            if (entry[2] == TYPE_PRG && name_matches(entry + 5, name, length)) {
                unsigned t = entry[3], f = entry[4], k;
                size_t got = 0;
                uint8_t *out = (uint8_t *)core_alloc(MAX_SECTORS * 254u);
                for (k = 0; t != 0 && k < MAX_SECTORS; k++) {
                    size_t used;
                    if (!c64_disk_read_sector(d, t, f, sector)) {
                        core_free(out);
                        return false;
                    }
                    used = sector[0] != 0 ? 254u : sector[1] >= 2u ? sector[1] - 1u : 0u;
                    memcpy(out + got, sector + 2, used);
                    got += used;
                    t = sector[0];
                    f = sector[1];
                }
                if (t != 0 || got < 2u) {
                    core_free(out);
                    return false;
                }
                *bytes = out;
                *size = got;
                return true;
            }
        }
        track = sector[0];
        s = sector[1];
    }
    return false;
}
