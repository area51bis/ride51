/*
 * emu/zx/zx_disk.h - A floppy disk as its tracks' bytes (D-060's Pentagon
 * step 2).
 *
 * Every image format becomes this, so the controller reads and writes
 * what a drive's head would: each track is the MFM byte stream of one
 * revolution (6250 bytes at 250 kbit/s and 300 rpm), with a bit per byte
 * telling the bytes written with a missing clock (the A1 of an address
 * mark's sync, C2), which no data byte can imitate. A sector is an ID
 * field (A1 A1 A1 FE, track, side, sector, size code, CRC) and a data
 * field (A1 A1 A1 FB, or F8 deleted, the bytes, CRC), with the gaps the
 * IBM format puts between them; read track, read address, write track
 * (a format) and protections that bend the format all work on it.
 *
 * Image files become tracks and come back from them in zx_disk_image
 * (TRD, SCL, FDI, UDI, TD0); this is the disk they share: formatting a
 * track from its sectors (zx_disk_format_track) and finding them again
 * (zx_disk_scan).
 *
 * Ownership: a disk owns its tracks (zx_disk_free). Thread-safety: none.
 */
#ifndef EMU_ZX_ZX_DISK_H
#define EMU_ZX_ZX_DISK_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define ZX_DISK_TRACK_BYTES   6250u   /* MFM, 250 kbit/s, 300 rpm */
#define ZX_DISK_MAX_CYLINDERS 86u     /* the most a drive steps to */

/* Address marks, after A1 A1 A1 (each with a missing clock). */
#define ZX_DISK_MARK_ID      0xFEu
#define ZX_DISK_MARK_DATA    0xFBu
#define ZX_DISK_MARK_DELETED 0xF8u

typedef struct ZxDisk {
    unsigned cylinders, sides;   /* the tracks formatted: the image's, more when
                                  * written past them */
    uint8_t *bytes;              /* every track a drive reaches, ZX_DISK_MAX_CYLINDERS
                                  * by 2 sides: (c, s) at (c * 2 + s) * ZX_DISK_TRACK_BYTES;
                                  * NULL: no disk */
    uint8_t *clockless;          /* a bit per byte: written with a missing clock */
    bool     write_protected;
    bool     modified;           /* written since opened or saved */
} ZxDisk;

/* A sector's conditions, as images keep them (ZxDiskSector.flags). */
#define ZX_SECTOR_DELETED  0x01u   /* its data mark is F8, not FB */
#define ZX_SECTOR_NO_DATA  0x02u   /* an ID with no data field after it */
#define ZX_SECTOR_BAD_ID   0x04u   /* the ID's CRC is wrong */
#define ZX_SECTOR_BAD_DATA 0x08u   /* the data's CRC is wrong */

/* A sector's data length by its size code: 128 << code (codes above 7
 * taken as 7). The WD1793 reads 128 << (code & 3) of them. */
CORE_INLINE size_t zx_disk_sector_length(uint8_t size_code)
{
    return (size_t)128u << (size_code > 7u ? 7u : size_code);
}

/* A sector to format (zx_disk_format_track): its ID field's values, its
 * conditions and its data (zx_disk_sector_length bytes, unless NO_DATA). */
typedef struct ZxDiskSector {
    uint8_t        track, side, sector, size_code;
    uint8_t        flags;        /* ZX_SECTOR_* */
    const uint8_t *data;
} ZxDiskSector;

/* A sector found on a track (zx_disk_scan): its ID, its conditions and
 * where its ID's and data's first bytes are in the track. */
typedef struct ZxDiskFound {
    uint8_t  track, side, sector, size_code;
    uint8_t  flags;              /* ZX_SECTOR_* */
    unsigned id_at, data_at;     /* data_at: none with NO_DATA */
} ZxDiskFound;

#define ZX_DISK_MOST_SECTORS 64u  /* more cannot fit in a track */

/* A disk of `cylinders` and `sides`, unformatted (every byte 4Eh). */
void zx_disk_create(ZxDisk *disk, unsigned cylinders, unsigned sides);
void zx_disk_free(ZxDisk *disk);

CORE_INLINE bool zx_disk_present(const ZxDisk *disk)
{
    return disk->bytes != NULL;
}

/* Track (cylinder, side)'s ZX_DISK_TRACK_BYTES bytes; NULL with no disk
 * or past the tracks a drive reaches. */
uint8_t *zx_disk_track(const ZxDisk *disk, unsigned cylinder, unsigned side);

/* Whether byte `at` of track (cylinder, side) was written with a missing
 * clock; and writing a byte (its clock with it). */
bool zx_disk_clockless(const ZxDisk *disk, unsigned cylinder, unsigned side, unsigned at);
void zx_disk_write(ZxDisk *disk, unsigned cylinder, unsigned side, unsigned at, uint8_t value,
                   bool clockless);

/* The CRC of address marks and fields (CCITT: x^16 + x^12 + x^5 + 1,
 * from FFFFh before the first A1). */
uint16_t zx_disk_crc(uint16_t crc, uint8_t byte);
#define ZX_DISK_CRC_AFTER_SYNC 0xCDB4u   /* the CRC of A1 A1 A1 */

/* Formats track (cylinder, side) as the WD1793 and TR-DOS write one: a
 * gap of 10 bytes 4Eh after the index, then each sector (12 bytes 00h,
 * A1 A1 A1 FE, its ID, CRC, 22 bytes 4Eh, 12 bytes 00h, A1 A1 A1 FB or
 * F8, the data, CRC, `gap3` bytes 4Eh), then 4Eh to the end of the track;
 * a wrong CRC where the sector's flags say so, no data field with
 * NO_DATA. When they do not fit, gap 3 is made shorter (down to a byte);
 * false if they still do not fit in the track. */
bool zx_disk_format_track(ZxDisk *disk, unsigned cylinder, unsigned side,
                          const ZxDiskSector *sectors, unsigned count, unsigned gap3);

/* Searches track (cylinder, side) from byte `from` for an address mark
 * (A1 A1 A1 and a byte), up to `within` bytes on (wrapping round the
 * track). Returns the distance from `from` to the byte after the mark
 * (an ID's track, a data field's first byte), the mark in `*mark`; or
 * -1. */
long zx_disk_find_mark(const ZxDisk *disk, unsigned cylinder, unsigned side, unsigned from,
                       unsigned within, uint8_t *mark);

/* The sectors of track (cylinder, side) in the order they pass the head
 * from the index (up to `most`), as the WD1793 finds them: an ID mark,
 * its CRC checked; a data mark within 43 bytes of it, its CRC checked
 * over zx_disk_sector_length bytes. Returns how many. */
unsigned zx_disk_scan(const ZxDisk *disk, unsigned cylinder, unsigned side, ZxDiskFound *out,
                      unsigned most);

/* `length` bytes of track (cylinder, side) from byte `at` (round the
 * index if they go past it). */
void zx_disk_read(const ZxDisk *disk, unsigned cylinder, unsigned side, unsigned at,
                  uint8_t *out, size_t length);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_DISK_H */
