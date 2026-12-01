/*
 * emu/cpc/cpc_amsdos.c - What an AMSDOS disk holds (see cpc_amsdos.h).
 */
#include "emu/cpc/cpc_amsdos.h"

#include "core/alloc.h"
#include "fileformat/cpc/fmt_cpc_amsdos.h"

#include <stdio.h>
#include <string.h>

#define SECTOR_BYTES    512u
#define DIR_SECTORS     4u
#define ENTRY_BYTES     32u
#define ENTRIES         (DIR_SECTORS * SECTOR_BYTES / ENTRY_BYTES)
#define MOST_SECTORS    32u
#define SECTORS_TRACK   9u
#define BLOCK_SECTORS   2u       /* 1 KB blocks */
#define EXTENT_BLOCKS   16u      /* an entry's block numbers */
#define HEADER_BYTES    128u

/* Where each format's directory starts. */
static const struct {
    uint8_t track, first_sector;
} FORMATS[] = {
    { 0, 0xC1u },        /* data */
    { 2, 0x41u },        /* system */
};

/* The extensions RUN" finds without being told. */
static const char *const PROGRAM_EXTENSIONS[] = { "BAS", "BIN", "   " };

/* Sector `sector` of track `track` (512 bytes) to `out`; false if it is not there. */
static bool read_sector(const Disk *disk, unsigned track, unsigned sector, uint8_t *out)
{
    DiskFound found[MOST_SECTORS];
    unsigned n = disk_scan(disk, track, 0, found, MOST_SECTORS), i;
    for (i = 0; i < n; i++) {
        if (found[i].sector == sector && disk_sector_length(found[i].size_code) == SECTOR_BYTES) {
            disk_read(disk, track, 0, found[i].data_at, out, SECTOR_BYTES);
            return true;
        }
    }
    return false;
}

/* Logical sector `n` of format `f` (from its directory's first): the blocks are pairs. */
static bool read_logical(const Disk *disk, size_t f, unsigned n, uint8_t *out)
{
    return read_sector(disk, FORMATS[f].track + n / SECTORS_TRACK,
                       FORMATS[f].first_sector + n % SECTORS_TRACK, out);
}

/* The directory of `disk` in `dir` and its format; false if its sectors are not there. */
static bool read_directory(const Disk *disk, uint8_t dir[DIR_SECTORS * SECTOR_BYTES],
                           size_t *format)
{
    size_t f;
    for (f = 0; f < CORE_ARRAY_COUNT(FORMATS); f++) {
        unsigned s;
        for (s = 0; s < DIR_SECTORS && read_logical(disk, f, s, dir + s * SECTOR_BYTES); s++) {
        }
        if (s == DIR_SECTORS) {
            *format = f;
            return true;
        }
    }
    return false;
}

/* Entry `e`'s name or extension without its flags (bit 7), blanks kept. */
static void field(const uint8_t *e, unsigned from, unsigned length, char *out)
{
    unsigned i;
    for (i = 0; i < length; i++) {
        out[i] = (char)(e[from + i] & 0x7Fu);
    }
    out[length] = '\0';
}

static bool is_program(const char *extension)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(PROGRAM_EXTENSIONS); i++) {
        if (strcmp(extension, PROGRAM_EXTENSIONS[i]) == 0) {
            return true;
        }
    }
    return false;
}

/* "NAME" (blanks dropped), with ".EXT" unless RUN" finds it alone. */
static void run_name(const char *base, const char *extension, char name[CPC_AMSDOS_NAME_MAX])
{
    int length = (int)strcspn(base, " ");
    if (is_program(extension)) {
        snprintf(name, CPC_AMSDOS_NAME_MAX, "%.*s", length, base);
    } else {
        snprintf(name, CPC_AMSDOS_NAME_MAX, "%.*s.%.*s", length, base,
                 (int)strcspn(extension, " "), extension);
    }
}

/* The directory's entry of the program RUN" runs (cpc_amsdos_program), or -1. */
static int find_program(const uint8_t *dir)
{
    char base[9], extension[4];
    int first = -1;
    unsigned i;
    for (i = 0; i < ENTRIES; i++) {
        const uint8_t *e = dir + i * ENTRY_BYTES;
        if (e[0] > 15u || e[12] != 0) {               /* free, or a later extent */
            continue;
        }
        field(e, 1, 8, base);
        field(e, 9, 3, extension);
        if (strcmp(base, "DISC    ") == 0) {
            return (int)i;
        }
        if (first < 0 && is_program(extension)) {
            first = (int)i;
        }
    }
    return first;
}

bool cpc_amsdos_program(const Disk *disk, char name[CPC_AMSDOS_NAME_MAX])
{
    uint8_t dir[DIR_SECTORS * SECTOR_BYTES];
    char base[9], extension[4];
    size_t format;
    int entry;
    if (!disk_present(disk) || !read_directory(disk, dir, &format) ||
        (entry = find_program(dir)) < 0) {
        return false;
    }
    field(dir + (unsigned)entry * ENTRY_BYTES, 1, 8, base);
    field(dir + (unsigned)entry * ENTRY_BYTES, 9, 3, extension);
    run_name(base, extension, name);
    return true;
}

/* Whether entry `e` is an extent of the file of entry `of` (its user, name and extension). */
static bool same_file(const uint8_t *e, const uint8_t *of)
{
    unsigned i;
    if (e[0] != of[0]) {
        return false;
    }
    for (i = 1; i < 12; i++) {
        if ((e[i] & 0x7Fu) != (of[i] & 0x7Fu)) {
            return false;
        }
    }
    return true;
}

/* The file of entry `of`, its extents in order, its blocks' bytes to `out` (`most` at most);
 * its bytes in `*length`. False if a sector is not there. */
static bool read_file(const Disk *disk, size_t format, const uint8_t *dir, const uint8_t *of,
                      uint8_t *out, size_t most, size_t *length)
{
    unsigned extent = 0, i, b, s;
    *length = 0;
    for (;;) {
        const uint8_t *e = NULL;
        for (i = 0; i < ENTRIES && e == NULL; i++) {
            const uint8_t *x = dir + i * ENTRY_BYTES;
            if (same_file(x, of) && (unsigned)(x[12] + 32u * x[14]) == extent) {
                e = x;
            }
        }
        if (e == NULL) {
            return extent > 0;
        }
        for (b = 0; b < EXTENT_BLOCKS && e[16 + b] != 0; b++) {
            for (s = 0; s < BLOCK_SECTORS; s++) {
                uint8_t sector[SECTOR_BYTES];
                if (!read_logical(disk, format, e[16 + b] * BLOCK_SECTORS + s, sector)) {
                    return false;
                }
                if (*length + SECTOR_BYTES <= most) {
                    memcpy(out + *length, sector, SECTOR_BYTES);
                    *length += SECTOR_BYTES;
                }
            }
        }
        extent++;
    }
}

bool cpc_amsdos_read_program(const Disk *disk, CpcProgram *program)
{
    size_t most = HEADER_BYTES + CPC_PROGRAM_MAX + 2u * SECTOR_BYTES, format, length;
    uint8_t *file = (uint8_t *)core_alloc(most);
    uint8_t dir[DIR_SECTORS * SECTOR_BYTES];
    FmtCpcAmsdosHeader h;
    int entry;
    bool ok = disk_present(disk) && read_directory(disk, dir, &format) &&
              (entry = find_program(dir)) >= 0 &&
              read_file(disk, format, dir, dir + (unsigned)entry * ENTRY_BYTES, file, most,
                        &length) &&
              length >= HEADER_BYTES && fmt_cpc_amsdos_header_read(file, &h) &&
              (h.type & 0x0Eu) == FMT_CPC_AMSDOS_BINARY && h.length <= CPC_PROGRAM_MAX &&
              h.length <= length - HEADER_BYTES;
    if (ok) {
        program->load = h.load;
        program->exec = h.entry;
        program->length = h.length;
        memcpy(program->data, file + HEADER_BYTES, h.length);
    }
    core_free(file);
    return ok;
}
