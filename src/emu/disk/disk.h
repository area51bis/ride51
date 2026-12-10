/*
 * emu/disk/disk.h - A floppy disk as its tracks' bytes (D-060's Pentagon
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
 * (TRD, SCL, FDI, UDI, TD0, DSK); this is the disk they share: formatting
 * a track from its sectors (disk_format_track) and finding them again
 * (disk_scan). Bytes may be weak (a copy protection's: written so that
 * each read gives another value), as extended DSK images keep them.
 *
 * A drive (DiskDrive) holds a disk and its head's cylinder; the disk turns
 * at 300 rpm, its time counted in bytes (DiskClock), for the
 * controllers (disk_wd1793, disk_upd765).
 *
 * Ownership: a disk owns its tracks (disk_free). Thread-safety: none.
 */
#ifndef EMU_DISK_DISK_H
#define EMU_DISK_DISK_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define DISK_TRACK_BYTES   6250u      /* MFM, 250 kbit/s, 300 rpm */
#define DISK_MAX_CYLINDERS 86u        /* the most a drive steps to */

/* Address marks, after A1 A1 A1 (each with a missing clock). */
#define DISK_MARK_ID      0xFEu
#define DISK_MARK_DATA    0xFBu
#define DISK_MARK_DELETED 0xF8u

typedef struct Disk {
    unsigned cylinders, sides;   /* the tracks formatted: the image's, more when
                                  * written past them */
    uint8_t *bytes;              /* every track a drive reaches, DISK_MAX_CYLINDERS
                                  * by 2 sides: (c, s) at (c * 2 + s) * DISK_TRACK_BYTES;
                                  * NULL: no disk */
    uint8_t *clockless;          /* a bit per byte: written with a missing clock */
    uint8_t *weak;               /* a bit per byte: weak (NULL: none on the disk) */
    uint32_t weak_reads;         /* varies what weak bytes read */
    bool     write_protected;
    bool     modified;           /* written since opened or saved */
} Disk;

/* A sector's conditions, as images keep them (DiskSector.flags). */
#define DISK_SECTOR_DELETED  0x01u   /* its data mark is F8, not FB */
#define DISK_SECTOR_NO_DATA  0x02u   /* an ID with no data field after it */
#define DISK_SECTOR_BAD_ID   0x04u   /* the ID's CRC is wrong */
#define DISK_SECTOR_BAD_DATA 0x08u   /* the data's CRC is wrong */

/* A sector's data length by its size code: 128 << code (codes above 7
 * taken as 7). The WD1793 reads 128 << (code & 3) of them. */
CORE_INLINE size_t disk_sector_length(uint8_t size_code)
{
    return (size_t)128u << (size_code > 7u ? 7u : size_code);
}

/* A sector to format (disk_format_track): its ID field's values, its
 * conditions and its data (`length` bytes, 0: disk_sector_length's;
 * none with NO_DATA), and which of them are weak (NULL: none; else a
 * byte per data byte, not 0: weak). */
typedef struct DiskSector {
    uint8_t        track, side, sector, size_code;
    uint8_t        flags;        /* DISK_SECTOR_* */
    uint16_t       length;
    const uint8_t *data;
    const uint8_t *weak;
} DiskSector;

/* A sector found on a track (disk_scan): its ID, its conditions and
 * where its ID's and data's first bytes are in the track. */
typedef struct DiskFound {
    uint8_t  track, side, sector, size_code;
    uint8_t  flags;              /* DISK_SECTOR_* */
    unsigned id_at, data_at;     /* data_at: none with NO_DATA */
} DiskFound;

#define DISK_MOST_SECTORS 64u     /* more cannot fit in a track */

/* A disk of `cylinders` and `sides`, unformatted (every byte 4Eh). */
void disk_create(Disk *disk, unsigned cylinders, unsigned sides);
void disk_free(Disk *disk);

CORE_INLINE bool disk_present(const Disk *disk)
{
    return disk->bytes != NULL;
}

/* Track (cylinder, side)'s DISK_TRACK_BYTES bytes; NULL with no disk
 * or past the tracks a drive reaches. */
uint8_t *disk_track(const Disk *disk, unsigned cylinder, unsigned side);

/* Whether byte `at` of track (cylinder, side) was written with a missing
 * clock; and writing a byte (its clock with it). */
bool disk_clockless(const Disk *disk, unsigned cylinder, unsigned side, unsigned at);
void disk_write(Disk *disk, unsigned cylinder, unsigned side, unsigned at, uint8_t value,
                bool clockless);

/* The CRC of address marks and fields (CCITT: x^16 + x^12 + x^5 + 1,
 * from FFFFh before the first A1). */
uint16_t disk_crc(uint16_t crc, uint8_t byte);
#define DISK_CRC_AFTER_SYNC 0xCDB4u      /* the CRC of A1 A1 A1 */

/* How a track is laid out: gap 3's 4Eh bytes after each sector's data;
 * after the index the IBM format's index mark (80 bytes 4Eh, 12 00h,
 * C2 C2 C2 FC, 50 4Eh, as the µPD765 formats) or not (10 bytes 4Eh, as
 * the WD1793 and TR-DOS do). */
typedef struct DiskLayout {
    unsigned gap3;
    bool     index_mark;
} DiskLayout;

/* Formats track (cylinder, side) as `layout` says: the index's gap, then
 * each sector (12 bytes 00h, A1 A1 A1 FE, its ID, CRC, 22 bytes 4Eh, 12
 * bytes 00h, A1 A1 A1 FB or F8, the data, CRC, gap 3), then 4Eh to the
 * end of the track; a wrong CRC where the sector's flags say so, no data
 * field with NO_DATA. When they do not fit, gap 3 is made shorter (down
 * to a byte); false if they still do not fit in the track. */
bool disk_format_track(Disk *disk, unsigned cylinder, unsigned side,
                       const DiskSector *sectors, unsigned count,
                       const DiskLayout *layout);

/* Searches track (cylinder, side) from byte `from` for an address mark
 * (A1 A1 A1 and a byte), up to `within` bytes on (wrapping round the
 * track). Returns the distance from `from` to the byte after the mark
 * (an ID's track, a data field's first byte), the mark in `*mark`; or
 * -1. */
long disk_find_mark(const Disk *disk, unsigned cylinder, unsigned side, unsigned from,
                    unsigned within, uint8_t *mark);

/* The sectors of track (cylinder, side) in the order they pass the head
 * from the index (up to `most`), as the WD1793 finds them: an ID mark,
 * its CRC checked; a data mark within 43 bytes of it, its CRC checked
 * over disk_sector_length bytes. Returns how many. */
unsigned disk_scan(const Disk *disk, unsigned cylinder, unsigned side, DiskFound *out,
                   unsigned most);

/* `length` bytes of track (cylinder, side) from byte `at` (round the
 * index if they go past it), weak bytes as they were written. */
void disk_read(const Disk *disk, unsigned cylinder, unsigned side, unsigned at,
               uint8_t *out, size_t length);

/* Whether byte `at` of track (cylinder, side) is weak; and makes it so. */
bool disk_weak(const Disk *disk, unsigned cylinder, unsigned side, unsigned at);
void disk_set_weak(Disk *disk, unsigned cylinder, unsigned side, unsigned at);

/* Byte `at` of track (cylinder, side) as a controller's head reads it: a
 * weak byte differs from read to read (4Eh past the tracks or with no
 * disk). */
uint8_t disk_head_read(Disk *disk, unsigned cylinder, unsigned side, unsigned at);

/* ---- Drives and the disk's time ---------------------------------------------------- */

typedef struct DiskDrive {
    Disk     disk;
    unsigned cylinder;            /* where the head is, 0 to DISK_MAX_CYLINDERS - 1 */
} DiskDrive;

/* Time on a disk turning at 300 rpm, counted in bytes: byte g (since the
 * machine started) passes the head from T-state disk_time_of(g);
 * index pulses come at multiples of DISK_TRACK_BYTES. */
typedef uint64_t DiskByte;

typedef struct DiskClock {
    uint32_t rev;                 /* T-states a revolution takes (200 ms) */
    uint32_t ms;                  /* T-states a millisecond */
} DiskClock;

CORE_INLINE void disk_clock_init(DiskClock *clock, uint32_t cpu_hz)
{
    clock->rev = cpu_hz / 5u;
    clock->ms = cpu_hz / 1000u;
}

CORE_INLINE uint64_t disk_time_of(const DiskClock *clock, DiskByte g)
{
    return (g * clock->rev + DISK_TRACK_BYTES - 1u) / DISK_TRACK_BYTES;
}

/* The first byte that starts at `t` or later. */
CORE_INLINE DiskByte disk_byte_from(const DiskClock *clock, uint64_t t)
{
    return (t * DISK_TRACK_BYTES + clock->rev - 1u) / clock->rev;
}

/* The first index (a byte number) after byte `g`, and at `g` or after. */
CORE_INLINE DiskByte disk_index_after(DiskByte g)
{
    return (g / DISK_TRACK_BYTES + 1u) * DISK_TRACK_BYTES;
}

CORE_INLINE DiskByte disk_index_from(DiskByte g)
{
    return (g + DISK_TRACK_BYTES - 1u) / DISK_TRACK_BYTES * DISK_TRACK_BYTES;
}

CORE_EXTERN_C_END

#endif /* EMU_DISK_DISK_H */
