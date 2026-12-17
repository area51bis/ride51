/*
 * emu/atari/atari_disk.c - A disk drive and its disk (see atari_disk.h).
 */
#include "emu/atari/atari_disk.h"

#include "core/alloc.h"

#include <string.h>

#define ATR_HEADER     16u
#define ATR_MAGIC      0x0296u
#define BOOT_SECTORS   3u           /* 128 bytes even on a double density disk */
#define SD_SECTORS     720u
#define ED_SECTORS     1040u
#define TRACKS         40u
#define RPM            288u
#define STEP_MS        20u
#define SETTLE_MS      10u
#define QUICK_US       300u         /* a command without the disk: the drive's own time */

/* The status's first byte: errors, the disk's kind. */
#define ST_WRITE_ERROR 0x04u
#define ST_PROTECTED   0x08u
#define ST_MOTOR       0x10u
#define ST_DOUBLE      0x20u
#define ST_ENHANCED    0x80u

/* ---- Geometry ---------------------------------------------------------------------- */

/* Sector `n`'s (1-based) bytes and length. */
static unsigned sector_length(const AtariDisk *d, unsigned n)
{
    return n <= BOOT_SECTORS ? 128u : d->sector_size;
}

static uint8_t *sector_at(const AtariDisk *d, unsigned n)
{
    size_t slot = d->padded ? d->sector_size : 128u;
    if (n <= BOOT_SECTORS) {
        return d->data + (size_t)(n - 1u) * slot;
    }
    return d->data + BOOT_SECTORS * slot + (size_t)(n - 1u - BOOT_SECTORS) * d->sector_size;
}

static size_t data_size(unsigned sectors, unsigned sector_size, bool padded)
{
    size_t boot = CORE_MIN(sectors, BOOT_SECTORS);
    return boot * (padded ? sector_size : 128u) + (size_t)(sectors - boot) * sector_size;
}

/* The disk made `sectors` of `sector_size` bytes (zeroed). */
static void shape(AtariDisk *d, unsigned sectors, unsigned sector_size, unsigned per_track)
{
    core_free(d->data);
    d->sectors = sectors;
    d->sector_size = sector_size;
    d->per_track = per_track;
    d->padded = false;
    d->size = data_size(sectors, sector_size, false);
    d->data = (uint8_t *)core_alloc(d->size);
    memset(d->data, 0, d->size);
}

/* The PERCOM block of the disk's geometry. */
static void percom_of(const AtariDisk *d, uint8_t *block)
{
    unsigned per_track = (d->sectors + TRACKS - 1u) / TRACKS;
    memset(block, 0, 12);
    block[0] = TRACKS;
    block[1] = 1;
    block[2] = (uint8_t)(per_track >> 8);
    block[3] = (uint8_t)per_track;
    block[5] = d->sector_size == 128u && d->sectors <= SD_SECTORS ? 0u : 4u;   /* FM, MFM */
    block[6] = (uint8_t)(d->sector_size >> 8);
    block[7] = (uint8_t)d->sector_size;
    block[8] = 0xFFu;
}

bool atari_disk_open(AtariDisk *d, const uint8_t *atr, size_t size, CoreError *err)
{
    size_t bytes;
    unsigned sector_size;
    memset(d, 0, sizeof *d);
    if (atr == NULL) {
        shape(d, SD_SECTORS, 128u, 18u);
        percom_of(d, d->percom);
        return true;
    }
    if (size < ATR_HEADER || (atr[0] | atr[1] << 8) != ATR_MAGIC) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "not an ATR image");
        return false;
    }
    bytes = ((size_t)(atr[2] | atr[3] << 8) | (size_t)atr[6] << 16) * 16u;
    sector_size = atr[4] | atr[5] << 8;
    bytes = CORE_MIN(bytes, size - ATR_HEADER);
    if (sector_size != 128u && sector_size != 256u) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "an ATR image of %u-byte sectors",
                       sector_size);
        return false;
    }
    d->sector_size = sector_size;
    if (sector_size == 128u) {
        d->sectors = (unsigned)(bytes / 128u);
    } else if (bytes >= BOOT_SECTORS * 128u && (bytes - BOOT_SECTORS * 128u) % 256u == 0) {
        d->sectors = (unsigned)((bytes - BOOT_SECTORS * 128u) / 256u) + BOOT_SECTORS;
    } else {
        d->padded = true;                       /* the boot sectors in 256-byte slots */
        d->sectors = (unsigned)(bytes / 256u);
    }
    if (d->sectors == 0) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "an ATR image without sectors");
        return false;
    }
    d->per_track = sector_size == 128u && d->sectors > SD_SECTORS ? 26u : 18u;
    d->size = data_size(d->sectors, sector_size, d->padded);
    d->data = (uint8_t *)core_alloc(d->size);
    memset(d->data, 0, d->size);
    memcpy(d->data, atr + ATR_HEADER, CORE_MIN(d->size, bytes));
    percom_of(d, d->percom);
    return true;
}

void atari_disk_close(AtariDisk *d)
{
    core_free(d->data);
    memset(d, 0, sizeof *d);
}

void atari_disk_image(const AtariDisk *d, uint8_t **atr, size_t *size)
{
    size_t paragraphs = d->size / 16u;
    uint8_t *out = (uint8_t *)core_alloc(ATR_HEADER + d->size);
    memset(out, 0, ATR_HEADER);
    out[0] = (uint8_t)ATR_MAGIC;
    out[1] = (uint8_t)(ATR_MAGIC >> 8);
    out[2] = (uint8_t)paragraphs;
    out[3] = (uint8_t)(paragraphs >> 8);
    out[4] = (uint8_t)d->sector_size;
    out[5] = (uint8_t)(d->sector_size >> 8);
    out[6] = (uint8_t)(paragraphs >> 16);
    memcpy(out + ATR_HEADER, d->data, d->size);
    *atr = out;
    *size = ATR_HEADER + d->size;
}

/* ---- Timing ----------------------------------------------------------------------- */

/* Where sector `n` is on its track: its slot, the odd sectors first then the even (single
 * and enhanced density), every third (double). */
static unsigned slot_of(const AtariDisk *d, unsigned n)
{
    unsigned index = (n - 1u) % d->per_track;
    if (d->sector_size == 256u) {
        unsigned third = d->per_track / 3u;
        return (index % 3u) * third + index / 3u;
    }
    return index % 2u == 0 ? index / 2u : (d->per_track + 1u) / 2u + index / 2u;
}

static uint64_t ms(uint32_t hz, unsigned n)
{
    return (uint64_t)hz * n / 1000u;
}

/* The head moved to sector `n`'s track and the sector read or written under it. */
static uint64_t sector_time(AtariDisk *d, unsigned n, uint64_t now, uint32_t hz)
{
    uint64_t turn = (uint64_t)hz * 60u / RPM, part = turn / d->per_track, seek = 0, at, start;
    unsigned track = CORE_MIN((n - 1u) / d->per_track, TRACKS - 1u);
    if (track != d->track) {
        seek = ms(hz, STEP_MS) * (track > d->track ? track - d->track : d->track - track)
               + ms(hz, SETTLE_MS);
        d->track = track;
    }
    at = (now + seek) % turn;
    start = slot_of(d, n) * part;
    return seek + (start + turn - at) % turn + part;
}

/* ---- Commands --------------------------------------------------------------------- */

typedef struct Command Command;
typedef AtariDiskAnswer (*CommandFn)(AtariDisk *d, uint16_t aux, const uint8_t *in, uint8_t *out,
                                     unsigned *out_length);

enum { IN_NONE, IN_SECTOR, IN_PERCOM };
enum { TIME_QUICK, TIME_SECTOR, TIME_FORMAT };

struct Command {
    uint8_t   command;
    uint8_t   in;                /* IN_*: the data frame it takes */
    uint8_t   time;              /* TIME_* */
    bool      sector;            /* aux names a sector, which must be on the disk */
    CommandFn fn;
};

/* A write's or a format's: refused on a protected disk (the status says so). */
static bool protected_fails(AtariDisk *d)
{
    d->status = d->write_protected ? ST_WRITE_ERROR : 0u;
    return d->write_protected;
}

static AtariDiskAnswer cmd_read(AtariDisk *d, uint16_t aux, const uint8_t *in, uint8_t *out,
                                unsigned *out_length)
{
    CORE_UNUSED(in);
    d->status = 0;
    *out_length = sector_length(d, aux);
    memcpy(out, sector_at(d, aux), *out_length);
    return ATARI_DISK_COMPLETE;
}

static AtariDiskAnswer cmd_write(AtariDisk *d, uint16_t aux, const uint8_t *in, uint8_t *out,
                                 unsigned *out_length)
{
    CORE_UNUSED(out);
    CORE_UNUSED(out_length);
    if (protected_fails(d)) {
        return ATARI_DISK_ERROR;
    }
    memcpy(sector_at(d, aux), in, sector_length(d, aux));
    d->modified = true;
    return ATARI_DISK_COMPLETE;
}

static AtariDiskAnswer cmd_status(AtariDisk *d, uint16_t aux, const uint8_t *in, uint8_t *out,
                                  unsigned *out_length)
{
    CORE_UNUSED(aux);
    CORE_UNUSED(in);
    out[0] = (uint8_t)(d->status | ST_MOTOR | (d->write_protected ? ST_PROTECTED : 0u)
                       | (d->sector_size == 256u ? ST_DOUBLE : 0u)
                       | (d->per_track == 26u ? ST_ENHANCED : 0u));
    out[1] = (uint8_t)(d->write_protected ? 0xBFu : 0xFFu);   /* the controller's, inverted */
    out[2] = 0xE0u;                                          /* the format's timeout */
    out[3] = 0x00u;
    *out_length = 4;
    return ATARI_DISK_COMPLETE;
}

/* A format: the disk made of the geometry given, its sectors zeroed; the bad sectors' list
 * (none: FFh FFh first). */
static AtariDiskAnswer format(AtariDisk *d, unsigned sectors, unsigned size, unsigned per_track,
                              uint8_t *out, unsigned *out_length)
{
    if (protected_fails(d)) {
        return ATARI_DISK_ERROR;
    }
    shape(d, sectors, size, per_track);
    d->modified = true;
    *out_length = size;
    memset(out, 0, size);
    out[0] = out[1] = 0xFFu;
    return ATARI_DISK_COMPLETE;
}

static AtariDiskAnswer cmd_format(AtariDisk *d, uint16_t aux, const uint8_t *in, uint8_t *out,
                                  unsigned *out_length)
{
    const uint8_t *p = d->percom;
    unsigned per_track = (unsigned)(p[2] << 8 | p[3]), size = (unsigned)(p[6] << 8 | p[7]);
    CORE_UNUSED(aux);
    CORE_UNUSED(in);
    if (size != 128u && size != 256u) {
        size = 128u;
    }
    per_track = CORE_MAX(per_track, 1u);
    return format(d, per_track * p[0] * (p[4] + 1u), size,
                  per_track == 26u || size == 256u ? per_track : 18u, out, out_length);
}

static AtariDiskAnswer cmd_format_enhanced(AtariDisk *d, uint16_t aux, const uint8_t *in,
                                           uint8_t *out, unsigned *out_length)
{
    CORE_UNUSED(aux);
    CORE_UNUSED(in);
    return format(d, ED_SECTORS, 128u, 26u, out, out_length);
}

static AtariDiskAnswer cmd_read_percom(AtariDisk *d, uint16_t aux, const uint8_t *in,
                                       uint8_t *out, unsigned *out_length)
{
    CORE_UNUSED(aux);
    CORE_UNUSED(in);
    memcpy(out, d->percom, 12);
    *out_length = 12;
    return ATARI_DISK_COMPLETE;
}

static AtariDiskAnswer cmd_write_percom(AtariDisk *d, uint16_t aux, const uint8_t *in,
                                        uint8_t *out, unsigned *out_length)
{
    CORE_UNUSED(aux);
    CORE_UNUSED(out);
    CORE_UNUSED(out_length);
    memcpy(d->percom, in, 12);
    return ATARI_DISK_COMPLETE;
}

static const Command COMMANDS[] = {
    { 'R', IN_NONE, TIME_SECTOR, true, cmd_read },
    { 'W', IN_SECTOR, TIME_SECTOR, true, cmd_write },
    { 'P', IN_SECTOR, TIME_SECTOR, true, cmd_write },
    { 'S', IN_NONE, TIME_QUICK, false, cmd_status },
    { '!', IN_NONE, TIME_FORMAT, false, cmd_format },
    { '"', IN_NONE, TIME_FORMAT, false, cmd_format_enhanced },
    { 'N', IN_NONE, TIME_QUICK, false, cmd_read_percom },
    { 'O', IN_PERCOM, TIME_QUICK, false, cmd_write_percom },
};

static const Command *find(const AtariDisk *d, uint8_t command, uint16_t aux)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (COMMANDS[i].command == command) {
            return !COMMANDS[i].sector || (aux >= 1u && aux <= d->sectors) ? &COMMANDS[i]
                                                                           : NULL;
        }
    }
    return NULL;
}

bool atari_disk_accepts(const AtariDisk *d, uint8_t command, uint16_t aux)
{
    return find(d, command, aux) != NULL;
}

unsigned atari_disk_frame_in(const AtariDisk *d, uint8_t command, uint16_t aux)
{
    const Command *c = find(d, command, aux);
    static const unsigned PERCOM = 12;
    if (c == NULL || c->in == IN_NONE) {
        return 0;
    }
    return c->in == IN_PERCOM ? PERCOM : sector_length(d, aux);
}

AtariDiskAnswer atari_disk_command(AtariDisk *d, uint8_t command, uint16_t aux,
                                   const uint8_t *in, uint8_t *out, unsigned *out_length,
                                   uint64_t now, uint32_t hz, uint64_t *cycles)
{
    const Command *c = find(d, command, aux);
    *out_length = 0;
    *cycles = (uint64_t)hz * QUICK_US / 1000000u;
    if (d->data == NULL) {
        return ATARI_DISK_ERROR;
    }
    if (c == NULL) {
        return ATARI_DISK_NAK;
    }
    if (c->time == TIME_SECTOR) {
        *cycles += sector_time(d, aux, now, hz);
    } else if (c->time == TIME_FORMAT) {
        *cycles += ((uint64_t)hz * 60u / RPM + ms(hz, STEP_MS)) * TRACKS;
        d->track = TRACKS - 1u;
    }
    return c->fn(d, aux, in, out, out_length);
}
