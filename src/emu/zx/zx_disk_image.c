/*
 * emu/zx/zx_disk_image.c - TRD and SCL, and the Spectrum's formats (see
 * zx_disk_image.h).
 */
#include "emu/zx/zx_disk_image.h"

#include "core/alloc.h"
#include "fileformat/zx/fmt_zx_scl.h"
#include "fileformat/zx/fmt_zx_trd.h"

#include <string.h>

const DiskFormat zx_disk_format_trd = { "TRD", "*.trd", zx_disk_open_trd, zx_disk_save_trd };
const DiskFormat zx_disk_format_scl = { "SCL", "*.scl", zx_disk_open_scl, zx_disk_save_scl };

static const DiskFormat *const FORMATS[] = {
    &zx_disk_format_trd, &zx_disk_format_scl, &disk_format_fdi,
    &disk_format_udi,    &disk_format_td0,    &disk_format_dsk,
};

const DiskFormat *zx_disk_format_of(const char *name)
{
    return disk_format_of(FORMATS, CORE_ARRAY_COUNT(FORMATS), name);
}

/* ---- TRD ---------------------------------------------------------------------------- */

static const DiskLayout TRDOS_LAYOUT = { 60, false };     /* as TR-DOS formats */
#define TRDOS_SIZE 1u      /* size code: 256 bytes */

/* TR-DOS's order of sectors around a track: 1, 9, 2, 10 ... 8, 16. */
static unsigned trdos_sector_at(unsigned slot)
{
    return slot / 2u + 1u + (slot & 1u) * (FMT_ZX_TRD_SECTORS / 2u);
}

CoreStatus zx_disk_open_trd(Disk *d, const uint8_t *data, size_t size, CoreError *error)
{
    FmtZxTrdGeometry g;
    static const uint8_t ZEROS[FMT_ZX_TRD_SECTOR_SIZE] = { 0 };
    unsigned c, s, slot;
    if (!fmt_zx_trd_geometry(data, size, &g)) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "TRD: %zu bytes is not a disk of up to %u tracks", size,
                              FMT_ZX_TRD_MAX_CYLINDERS);
    }
    disk_create(d, g.cylinders, g.sides);
    for (c = 0; c < g.cylinders; c++) {
        for (s = 0; s < g.sides; s++) {
            DiskSector sectors[FMT_ZX_TRD_SECTORS];
            size_t track = ((size_t)c * g.sides + s) * FMT_ZX_TRD_TRACK_SIZE;
            for (slot = 0; slot < FMT_ZX_TRD_SECTORS; slot++) {
                unsigned number = trdos_sector_at(slot);
                size_t at = track + (number - 1u) * FMT_ZX_TRD_SECTOR_SIZE;
                DiskSector *x = &sectors[slot];
                memset(x, 0, sizeof *x);
                x->track = (uint8_t)c;
                x->side = (uint8_t)s;
                x->sector = (uint8_t)number;
                x->size_code = TRDOS_SIZE;
                x->flags = 0;
                x->data = at + FMT_ZX_TRD_SECTOR_SIZE <= size ? data + at : ZEROS;
            }
            disk_format_track(d, c, s, sectors, FMT_ZX_TRD_SECTORS, &TRDOS_LAYOUT);
        }
    }
    d->modified = false;
    return CORE_STATUS_OK;
}

/* Copies sector `number` (256 bytes, with a data field) of track (c, s)
 * into `out`; false if the track has none. */
static bool read_trdos_sector(const Disk *d, unsigned c, unsigned s, unsigned number,
                              uint8_t *out)
{
    DiskFound found[DISK_MOST_SECTORS];
    unsigned n = disk_scan(d, c, s, found, DISK_MOST_SECTORS), i;
    for (i = 0; i < n; i++) {
        const DiskFound *f = &found[i];
        if (f->sector == number && f->size_code == TRDOS_SIZE &&
            !(f->flags & DISK_SECTOR_NO_DATA)) {
            disk_read(d, c, s, f->data_at, out, FMT_ZX_TRD_SECTOR_SIZE);
            return true;
        }
    }
    return false;
}

CoreStatus zx_disk_save_trd(const Disk *d, uint8_t **out, size_t *size, CoreError *error)
{
    size_t bytes = (size_t)d->cylinders * d->sides * FMT_ZX_TRD_TRACK_SIZE;
    uint8_t *trd = (uint8_t *)core_alloc(bytes);
    unsigned c, s, n;
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            for (n = 1; n <= FMT_ZX_TRD_SECTORS; n++) {
                size_t at = (((size_t)c * d->sides + s) * FMT_ZX_TRD_SECTORS + n - 1u) *
                            FMT_ZX_TRD_SECTOR_SIZE;
                if (!read_trdos_sector(d, c, s, n, trd + at)) {
                    core_free(trd);
                    return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                          "TRD: track %u side %u has no sector %u of 256 bytes",
                                          c, s, n);
                }
            }
        }
    }
    *out = trd;
    *size = bytes;
    return CORE_STATUS_OK;
}

/* ---- SCL: through a TRD ------------------------------------------------------------- */

CoreStatus zx_disk_open_scl(Disk *d, const uint8_t *data, size_t size, CoreError *error)
{
    uint8_t *trd = NULL;
    size_t trd_size = 0;
    CoreStatus status = fmt_zx_scl_to_trd(data, size, &trd, &trd_size, error);
    if (status == CORE_STATUS_OK) {
        status = zx_disk_open_trd(d, trd, trd_size, error);
    }
    core_free(trd);
    return status;
}

CoreStatus zx_disk_save_scl(const Disk *d, uint8_t **out, size_t *size, CoreError *error)
{
    uint8_t *trd = NULL;
    size_t trd_size = 0;
    CoreStatus status = zx_disk_save_trd(d, &trd, &trd_size, error);
    if (status == CORE_STATUS_OK) {
        status = fmt_zx_trd_to_scl(trd, trd_size, out, size, error);
    }
    core_free(trd);
    return status;
}
