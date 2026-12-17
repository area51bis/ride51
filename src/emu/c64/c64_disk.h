/*
 * emu/c64/c64_disk.h - A 1541's disk as its tracks' GCR bits (19 §8b).
 *
 * Every track is the ring of bits one turn passes under the head, as the
 * DOS formats it: each sector a SYNC (ten or more 1s; five FFh bytes), its
 * header (08h, the checksum, the sector, the track, the disk's ID's two
 * bytes, 0Fh 0Fh: ten GCR bytes), a gap of 55h, a SYNC, its data block (07h,
 * 256 bytes, their XOR, 00h 00h: 325 GCR bytes), a gap; four bits a GCR
 * group of five, so no more than two 0s nor more than eight 1s follow one
 * another in the bytes. The tracks' lengths are the four zones' (7692,
 * 7142, 6666 and 6250 bytes: tracks 1-17, 18-24, 25-30, 31 on).
 *
 * D64 images (35 or 40 tracks, with or without an error byte a sector)
 * become tracks (c64_disk_open), their error bytes made into the faults
 * they name; what the drive writes changes the tracks, and a D64 is made
 * again from them (c64_disk_image: each sector found by its header; one
 * not found keeps the image's bytes, and an error byte: its own, or 20
 * (21 if nothing on its track is read)).
 *
 * Ownership: a disk owns its tracks (c64_disk_close). Thread-safety: none.
 */
#ifndef EMU_C64_C64_DISK_H
#define EMU_C64_C64_DISK_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define C64_DISK_TRACKS      42u     /* the head reaches track 42 */
#define C64_DISK_HALF_TRACKS (C64_DISK_TRACKS * 2u)
#define C64_DISK_SECTOR      256u
#define C64_DISK_MAX_SECTORS 768u    /* 40 tracks' */

typedef struct C64Disk {
    uint8_t *gcr[C64_DISK_HALF_TRACKS];   /* half track h (track h / 2 + 1, h even), or NULL:
                                           * nothing written there (no flux) */
    uint32_t bytes[C64_DISK_HALF_TRACKS]; /* its length */
    uint8_t *image;                       /* the D64's sectors (35 or 40 tracks' worth) */
    unsigned image_tracks;
    uint8_t  id[2];                       /* the disk's ID, as the BAM has it */
    uint8_t  errors[C64_DISK_MAX_SECTORS];  /* the D64's error bytes (0: none) */
    bool     write_protected;
    bool     modified;                    /* written since opened or saved */
    bool     loaded;
} C64Disk;

/* A D64 image (174848 or 196608 bytes, plus 683 or 768 error bytes) as tracks; NULL `data`:
 * a blank disk, never formatted (35 tracks). False with why in `error`. */
bool c64_disk_open(C64Disk *disk, const uint8_t *data, size_t size, CoreError *error);
void c64_disk_close(C64Disk *disk);

/* Track `track`'s (1-42) sectors: 21, 19, 18 or 17 by its zone; 0 past 40. */
unsigned c64_disk_sectors(unsigned track);

/* Its zone's density (3 on tracks 1-17 down to 0 from 31). */
unsigned c64_disk_density(unsigned track);

/* Half track `half_track`'s ring's bytes: its zone's (the nearest track's). */
uint32_t c64_disk_ring_bytes(unsigned half_track);

/* Half track `half_track`'s ring to write on: made (no flux) if there is none. */
uint8_t *c64_disk_ring_written(C64Disk *disk, unsigned half_track);

/* Sector `sector` of track `track` read from its GCR (its header found, its data block's
 * checksum right) into `out`. False if it cannot be read. */
bool c64_disk_read_sector(const C64Disk *disk, unsigned track, unsigned sector,
                          uint8_t out[C64_DISK_SECTOR]);

/* The program file a LOAD of `name` (PETSCII, `length` bytes) finds, as the DOS finds it: a
 * drive's "0:" and what follows a comma left out, `*` the rest of a name and `?` any
 * character; "*" alone the first file; only closed PRG files. Its bytes (its load address
 * first) in `*bytes` (core_free) and `*size`. False if not found or not readable. */
bool c64_disk_find_program(const C64Disk *disk, const uint8_t *name, size_t length,
                           uint8_t **bytes, size_t *size);

/* The disk as a D64 (its sectors read from the tracks, 40 tracks if any of 36-40 holds one,
 * else 35; with an error byte a sector when one is not read): `*out` (core_free it) of
 * `*size` bytes. */
void c64_disk_image(const C64Disk *disk, uint8_t **out, size_t *size);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_DISK_H */
