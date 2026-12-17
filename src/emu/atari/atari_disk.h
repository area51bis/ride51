/*
 * emu/atari/atari_disk.h - A disk drive on the serial bus and its disk (22 §8): the 1050's
 * protocol and timing, not its 6507.
 *
 * The disk is an ATR image's sectors: 128 bytes (single density, 720 sectors; enhanced, 1040)
 * or 256 (double density: its first three 128, as the drives read them), as many as the image
 * holds. The drive answers the commands (22 §8): R read a sector, W write it and verify, P
 * write it, S its status (4 bytes), ! format (the disk's density), " format in enhanced
 * density, N and O the PERCOM block (12 bytes: its geometry read, and set for the next
 * format). A command it does not know, or a sector out of the disk, is refused (NAK); a write
 * to a protected disk, a format to it, or any command with no disk in fails (Error).
 *
 * Timing: the head steps 20 ms a track (and settles 10 ms) from where it is; the disk turns
 * at 288 rpm, a track's sectors in the order the drives format them (single and enhanced
 * density: the odd sectors, then the even; double: every third), a sector read or written
 * once it has passed under the head.
 *
 * Ownership: a disk owns its sectors (atari_disk_close). Thread-safety: none.
 */
#ifndef EMU_ATARI_ATARI_DISK_H
#define EMU_ATARI_ATARI_DISK_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define ATARI_DISK_FRAME_MAX 256u    /* a data frame's bytes, at most */

/* A command's answer: refused (NAK), done (Complete) or failed (Error). */
typedef enum AtariDiskAnswer {
    ATARI_DISK_NAK = 'N',
    ATARI_DISK_COMPLETE = 'C',
    ATARI_DISK_ERROR = 'E'
} AtariDiskAnswer;

typedef struct AtariDisk {
    uint8_t *data;               /* the sectors; NULL: no disk */
    size_t   size;
    unsigned sectors;
    unsigned sector_size;        /* 128 or 256 */
    unsigned per_track;          /* 18 (single, double), 26 (enhanced) */
    bool     padded;             /* the first three sectors stored 256 bytes each */
    bool     write_protected;
    bool     modified;           /* written since opened or saved */
    /* the drive */
    unsigned track;              /* where the head is */
    uint8_t  status;             /* the last command's errors (the status's first byte) */
    uint8_t  percom[12];         /* the geometry the next format gives */
} AtariDisk;

/* An ATR image (16 bytes of header, then the sectors); NULL `data`: a blank single density
 * disk (720 sectors, never written). False with why in `error`. */
bool atari_disk_open(AtariDisk *disk, const uint8_t *data, size_t size, CoreError *error);
void atari_disk_close(AtariDisk *disk);

/* The disk as an ATR image (core_free it). */
void atari_disk_image(const AtariDisk *disk, uint8_t **atr, size_t *size);

/* The data frame's length command `command` with `aux` takes from the computer (0: none). */
unsigned atari_disk_frame_in(const AtariDisk *disk, uint8_t command, uint16_t aux);

/* Whether the drive knows `command` with `aux` (else NAK). */
bool atari_disk_accepts(const AtariDisk *disk, uint8_t command, uint16_t aux);

/* Command `command` with `aux` done: what it took (`in`, atari_disk_frame_in's length), what
 * it gives back (`out`, `*out_length` bytes: 0 none), the answer; `*cycles` how long the
 * drive takes at `cpu_hz` (its head moved, the sector under it), from `now` (the disk's turn
 * runs from 0). */
AtariDiskAnswer atari_disk_command(AtariDisk *disk, uint8_t command, uint16_t aux,
                                   const uint8_t *in, uint8_t *out, unsigned *out_length,
                                   uint64_t now, uint32_t cpu_hz, uint64_t *cycles);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_DISK_H */
