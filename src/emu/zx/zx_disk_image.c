/*
 * emu/zx/zx_disk_image.c - The formats by extension; TRD and SCL (see
 * zx_disk_image.h). FDI, UDI and TD0 are in their own files.
 */
#include "emu/zx/zx_disk_image.h"

#include "core/alloc.h"
#include "core/path.h"
#include "zxformat/zxformat_scl.h"
#include "zxformat/zxformat_trd.h"

#include <string.h>

typedef CoreStatus (*OpenFn)(ZxDisk *disk, const uint8_t *data, size_t size, CoreError *error);
typedef CoreStatus (*SaveFn)(const ZxDisk *disk, uint8_t **out, size_t *size, CoreError *error);

static const struct Format {
    const char *name;
    const char *pattern;
    OpenFn      open;
    SaveFn      save;
} FORMATS[ZX_DISK_FORMAT_COUNT] = {
    { "TRD", "*.trd", zx_disk_open_trd, zx_disk_save_trd },
    { "SCL", "*.scl", zx_disk_open_scl, zx_disk_save_scl },
    { "FDI", "*.fdi", zx_disk_open_fdi, zx_disk_save_fdi },
    { "UDI", "*.udi", zx_disk_open_udi, zx_disk_save_udi },
    { "TD0", "*.td0", zx_disk_open_td0, zx_disk_save_td0 },
    { "DSK", "*.dsk", zx_disk_open_dsk, zx_disk_save_dsk },
};

bool zx_disk_format_of(const char *name, ZxDiskFormat *format)
{
    unsigned i;
    for (i = 0; i < ZX_DISK_FORMAT_COUNT; i++) {
        if (core_path_match(core_str_from_cstr(FORMATS[i].pattern), core_str_from_cstr(name),
                            true)) {
            *format = (ZxDiskFormat)i;
            return true;
        }
    }
    return false;
}

const char *zx_disk_format_name(ZxDiskFormat format)
{
    return FORMATS[format].name;
}

CoreStatus zx_disk_open(ZxDisk *disk, ZxDiskFormat format, const uint8_t *data, size_t size,
                        CoreError *error)
{
    CoreStatus status;
    memset(disk, 0, sizeof *disk);
    status = FORMATS[format].open(disk, data, size, error);
    if (status != CORE_STATUS_OK) {
        zx_disk_free(disk);
    } else {
        disk->modified = false;
    }
    return status;
}

CoreStatus zx_disk_save(const ZxDisk *disk, ZxDiskFormat format, uint8_t **out, size_t *size,
                        CoreError *error)
{
    return FORMATS[format].save(disk, out, size, error);
}

/* ---- TRD ---------------------------------------------------------------------------- */

static const ZxDiskLayout TRDOS_LAYOUT = { 60, false };   /* as TR-DOS formats */
#define TRDOS_SIZE 1u      /* size code: 256 bytes */

/* TR-DOS's order of sectors around a track: 1, 9, 2, 10 ... 8, 16. */
static unsigned trdos_sector_at(unsigned slot)
{
    return slot / 2u + 1u + (slot & 1u) * (ZXFORMAT_TRD_SECTORS / 2u);
}

CoreStatus zx_disk_open_trd(ZxDisk *d, const uint8_t *data, size_t size, CoreError *error)
{
    ZxFormatTrdGeometry g;
    static const uint8_t ZEROS[ZXFORMAT_TRD_SECTOR_SIZE] = { 0 };
    unsigned c, s, slot;
    if (!zxformat_trd_geometry(data, size, &g)) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "TRD: %zu bytes is not a disk of up to %u tracks", size,
                              ZXFORMAT_TRD_MAX_CYLINDERS);
    }
    zx_disk_create(d, g.cylinders, g.sides);
    for (c = 0; c < g.cylinders; c++) {
        for (s = 0; s < g.sides; s++) {
            ZxDiskSector sectors[ZXFORMAT_TRD_SECTORS];
            size_t track = ((size_t)c * g.sides + s) * ZXFORMAT_TRD_TRACK_SIZE;
            for (slot = 0; slot < ZXFORMAT_TRD_SECTORS; slot++) {
                unsigned number = trdos_sector_at(slot);
                size_t at = track + (number - 1u) * ZXFORMAT_TRD_SECTOR_SIZE;
                ZxDiskSector *x = &sectors[slot];
                memset(x, 0, sizeof *x);
                x->track = (uint8_t)c;
                x->side = (uint8_t)s;
                x->sector = (uint8_t)number;
                x->size_code = TRDOS_SIZE;
                x->flags = 0;
                x->data = at + ZXFORMAT_TRD_SECTOR_SIZE <= size ? data + at : ZEROS;
            }
            zx_disk_format_track(d, c, s, sectors, ZXFORMAT_TRD_SECTORS, &TRDOS_LAYOUT);
        }
    }
    d->modified = false;
    return CORE_STATUS_OK;
}

/* Copies sector `number` (256 bytes, with a data field) of track (c, s)
 * into `out`; false if the track has none. */
static bool read_trdos_sector(const ZxDisk *d, unsigned c, unsigned s, unsigned number,
                              uint8_t *out)
{
    ZxDiskFound found[ZX_DISK_MOST_SECTORS];
    unsigned n = zx_disk_scan(d, c, s, found, ZX_DISK_MOST_SECTORS), i;
    for (i = 0; i < n; i++) {
        const ZxDiskFound *f = &found[i];
        if (f->sector == number && f->size_code == TRDOS_SIZE &&
            !(f->flags & ZX_SECTOR_NO_DATA)) {
            zx_disk_read(d, c, s, f->data_at, out, ZXFORMAT_TRD_SECTOR_SIZE);
            return true;
        }
    }
    return false;
}

CoreStatus zx_disk_save_trd(const ZxDisk *d, uint8_t **out, size_t *size, CoreError *error)
{
    size_t bytes = (size_t)d->cylinders * d->sides * ZXFORMAT_TRD_TRACK_SIZE;
    uint8_t *trd = (uint8_t *)core_alloc(bytes);
    unsigned c, s, n;
    for (c = 0; c < d->cylinders; c++) {
        for (s = 0; s < d->sides; s++) {
            for (n = 1; n <= ZXFORMAT_TRD_SECTORS; n++) {
                size_t at = (((size_t)c * d->sides + s) * ZXFORMAT_TRD_SECTORS + n - 1u) *
                            ZXFORMAT_TRD_SECTOR_SIZE;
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

CoreStatus zx_disk_open_scl(ZxDisk *d, const uint8_t *data, size_t size, CoreError *error)
{
    uint8_t *trd = NULL;
    size_t trd_size = 0;
    CoreStatus status = zxformat_scl_to_trd(data, size, &trd, &trd_size, error);
    if (status == CORE_STATUS_OK) {
        status = zx_disk_open_trd(d, trd, trd_size, error);
    }
    core_free(trd);
    return status;
}

CoreStatus zx_disk_save_scl(const ZxDisk *d, uint8_t **out, size_t *size, CoreError *error)
{
    uint8_t *trd = NULL;
    size_t trd_size = 0;
    CoreStatus status = zx_disk_save_trd(d, &trd, &trd_size, error);
    if (status == CORE_STATUS_OK) {
        status = zxformat_trd_to_scl(trd, trd_size, out, size, error);
    }
    core_free(trd);
    return status;
}
