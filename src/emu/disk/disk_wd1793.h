/*
 * emu/disk/disk_wd1793.h - The WD1793 floppy disk controller and its drives
 * (D-060's Pentagon step 2: the Beta 128's, clocked at 1 MHz; the MSX's
 * WD2793 has the same commands, D-098).
 *
 * Lazy: the controller's state is a function of time, brought up to the
 * time of each access (disk_wd_sync), so nothing runs per T-state or per
 * byte while nobody looks. The disks turn at 300 rpm, a byte passing the
 * head every 32 µs; a command meets the bytes when they pass, so data
 * comes and must be taken at the real rate (a byte not taken before the
 * next one is lost: LOST DATA), sectors are found where they are around
 * the track, and steps take their time.
 *
 * Commands, as the datasheet gives them at 1 MHz:
 * - Type I: Restore, Seek, Step, Step in, Step out (step rates 6, 12, 20,
 *   30 ms; u updates the track register; h loads the head; V verifies an
 *   ID with the track register's track after 30 ms, else SEEK ERROR after
 *   5 index pulses).
 * - Type II: Read sector, Write sector (m: the following sectors too; E:
 *   30 ms first; a0: a deleted data mark). Not ready: nothing but INTRQ
 *   (READY is the head loaded, as the Beta wires it, or the input the
 *   machine drives, `ready_wired`: then the command loads the head). The ID's track and sector must
 *   match (C, the side compare of 1793's 0x02, is honoured with S, 0x08);
 *   none after 5 index pulses: RECORD NOT FOUND; a data mark comes within
 *   43 bytes of its ID; a bad CRC: CRC ERROR; F8 read: record type 1. A
 *   write waits 22 bytes after the ID for its first byte (else LOST DATA),
 *   writes 12 bytes 00h, A1 A1 A1 and its mark, the data, the CRC and a
 *   byte 4Eh.
 * - Type III: Read address (the next ID's 6 bytes; the sector register
 *   takes its track), Read track (index to index, raw), Write track (from
 *   the index: F5 an A1 with a missing clock and the CRC preset, F6 a C2,
 *   F7 the CRC's two bytes; a byte not given in time: 00h and LOST DATA).
 * - Type IV: Force interrupt (I3: INTRQ now; I2: at each index pulse;
 *   0: none; the command stops; with none running the status is type
 *   I's).
 * Only MFM (double density) is read and written: with FM selected no ID
 * is found and Write track leaves the track unreadable (no marks). The
 * head stays loaded until 15 index pulses pass with no command. A
 * master reset (disk_wd_master_reset) loads 03h and on its release runs a
 * Restore. With no disk there are no index pulses: a search never ends
 * (only Force interrupt stops it), as on the real machine.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_DISK_DISK_WD1793_H
#define EMU_DISK_DISK_WD1793_H

#include "emu/common/emu_clock.h"
#include "emu/disk/disk.h"

CORE_EXTERN_C_BEGIN

#define DISK_WD_DRIVES 4

/* Status bits. */
#define DISK_WD_NOT_READY   0x80u
#define DISK_WD_PROTECTED   0x40u
#define DISK_WD_HEAD_LOADED 0x20u   /* type I */
#define DISK_WD_RECORD_TYPE 0x20u   /* read sector: a deleted mark */
#define DISK_WD_NOT_FOUND   0x10u   /* RECORD NOT FOUND; type I: SEEK ERROR */
#define DISK_WD_CRC_ERROR   0x08u
#define DISK_WD_LOST_DATA   0x04u   /* type I: TRACK 0 */
#define DISK_WD_DRQ         0x02u   /* type I: INDEX */
#define DISK_WD_BUSY        0x01u

typedef struct DiskWd1793 {
    DiskDrive drives[DISK_WD_DRIVES];
    uint8_t  wired;               /* the drives there (bit n: drive n; all after disk_wd_init):
                                   * selecting another, nothing answers (no TRACK 0, no disk) */
    unsigned drive;               /* the one selected */
    unsigned side;                /* the head selected */
    DiskClock clock;
    uint8_t  command, track, sector, data;
    uint8_t  status;              /* the bits a command set (BUSY, DRQ, INTRQ apart) */
    bool     busy, drq, intrq;
    bool     type1;               /* the status is type I's */
    bool     hld;                 /* head load output */
    bool     hlt;                 /* head load timing input (the Beta's port FFh bit 3) */
    bool     ready_wired;         /* READY is `ready`, the machine's (the MSX's drives);
                                   * false: the head loaded (the Beta's) */
    bool     ready;               /* the READY input, when wired */
    bool     fm;                  /* single density selected: disks are MFM, so nothing is
                                   * found, and a track written is unreadable */
    EmuTime  idle_since;          /* the last command's end: the head unloads 15 index
                                   * pulses later */
    bool     index_irq;           /* Force interrupt I2: INTRQ at each index pulse */
    EmuTime  index_irq_from;
    bool     step_in;             /* the last step's direction */
    bool     reset;               /* master reset held */
    /* the command under way */
    uint8_t  state;
    EmuTime  next;                /* when its next step falls due */
    uint64_t deadline;            /* a search's 5th index pulse (a byte number) */
    uint64_t g;                   /* the byte on the disk the command is at */
    bool     found;               /* the search found what it wanted */
    unsigned count, length;       /* bytes moved, to move; steps left */
    uint16_t crc;
    uint8_t  id[6];               /* the last ID read */
    bool     crc_second;          /* write track: F7's second byte is due */
} DiskWd1793;

/* A controller for a machine of `cpu_hz`, its drives empty. */
void disk_wd_init(DiskWd1793 *fdc, uint32_t cpu_hz);
void disk_wd_fini(DiskWd1793 *fdc);

/* Power on: the registers cleared, the heads at track 0. */
void disk_wd_power_on(DiskWd1793 *fdc);

/* The master reset input held (true) or released at `now`: released, a
 * Restore runs. */
void disk_wd_master_reset(DiskWd1793 *fdc, bool held, EmuTime now);

/* Brings the controller up to `now`. Every access does it first. */
void disk_wd_sync(DiskWd1793 *fdc, EmuTime now);

/* The registers, as the CPU sees them at `now`. */
void    disk_wd_write_command(DiskWd1793 *fdc, uint8_t value, EmuTime now);
uint8_t disk_wd_read_status(DiskWd1793 *fdc, EmuTime now);
void    disk_wd_write_track(DiskWd1793 *fdc, uint8_t value, EmuTime now);
uint8_t disk_wd_read_track(DiskWd1793 *fdc, EmuTime now);
void    disk_wd_write_sector(DiskWd1793 *fdc, uint8_t value, EmuTime now);
uint8_t disk_wd_read_sector(DiskWd1793 *fdc, EmuTime now);
void    disk_wd_write_data(DiskWd1793 *fdc, uint8_t value, EmuTime now);
uint8_t disk_wd_read_data(DiskWd1793 *fdc, EmuTime now);

/* INTRQ and DRQ at `now` (the Beta's port FFh). */
bool disk_wd_intrq(DiskWd1793 *fdc, EmuTime now);
bool disk_wd_drq(DiskWd1793 *fdc, EmuTime now);

/* The drive and head selected from `now`. */
void disk_wd_select(DiskWd1793 *fdc, unsigned drive, unsigned side, EmuTime now);

/* Whether the head is loaded at `now` (the Beta's READY). */
bool disk_wd_head_loaded(DiskWd1793 *fdc, EmuTime now);

/* Disks in and out of drive `drive` (0-3); the drive keeps its head. */
/* Takes `disk` (left empty). */
void       disk_wd_insert(DiskWd1793 *fdc, unsigned drive, Disk *disk);
void       disk_wd_eject(DiskWd1793 *fdc, unsigned drive);

CORE_EXTERN_C_END

#endif /* EMU_DISK_DISK_WD1793_H */
