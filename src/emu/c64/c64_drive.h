/*
 * emu/c64/c64_drive.h - A true 1541 on the serial bus (19 §8b, D-137).
 *
 * Its 6502 (emu/m6502) at 1 MHz, 2 KB of RAM, the DOS's 16 KB ROM and two
 * VIAs (emu/via): VIA 1 at 1800h the serial bus, VIA 2 at 1C00h the
 * mechanics; every 8 KB below 8000h, the ROM twice above.
 *
 * The bus: the C64 says what it pulls (c64_drive_set_c64_lines: ATN, CLK,
 * DATA) and reads the lines (c64_drive_lines). VIA 1 port B: DATA in (0),
 * DATA out (1), CLK in (2), CLK out (3), ATN acknowledge (4), the device
 * number's jumpers (5-6), ATN in (7, and CA1); an output's 1 (or an input,
 * floating high) pulls its line low through the 7406, and DATA too while
 * ATN in differs from ATN acknowledge.
 *
 * The mechanics: VIA 2 port B bits 0-1 the stepper's phase (the head
 * pulled to the nearest half track lined up with it: half track & 3),
 * 2 the motor, 3 the LED, 4 the write protect (0: protected; 0 for half a
 * second as a disk goes in or out), 5-6 the density, 7 SYNC (0 while ten
 * 1s or more pass under the head, reading); port A the byte read, or the
 * one to write; CA1 BYTE READY (a cycle low) after each eight bits past a
 * SYNC, the 6502's SO too while CA2 (SOE) is high; CB2 low writes. The
 * head runs lazily, bit by bit, to each access to VIA 2 and each BYTE
 * READY, the next foreseen as the 6502's SO.
 *
 * Time: its own cycles (EmuTime at C64_DRIVE_HZ); c64_drive_run runs it up
 * to a time, which the C64 gives before each access of its to the bus and
 * at each run's end, so the drive is never ahead of the C64 nor sees the
 * C64's lines early.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_C64_C64_DRIVE_H
#define EMU_C64_C64_DRIVE_H

#include "emu/c64/c64_disk.h"
#include "emu/m6502/m6502.h"
#include "emu/via/via.h"

CORE_EXTERN_C_BEGIN

#define C64_DRIVE_HZ       1000000u
#define C64_DRIVE_ROM_SIZE 0x4000u
#define C64_DRIVE_RAM_SIZE 0x800u

/* The serial bus's lines a side pulls low (C64DriveBus bits). */
#define C64_LINE_ATN  0x01u
#define C64_LINE_CLK  0x02u
#define C64_LINE_DATA 0x04u

/* A model: the 1541 or the 1541-II (their DOS; the same board here). */
typedef struct C64DriveModel {
    const char *id;            /* "1541", for --drive */
    const char *name;          /* "1541" */
    const char *rom_sha1s;     /* its DOS's good dumps */
} C64DriveModel;

extern const C64DriveModel c64_drive_1541;
extern const C64DriveModel c64_drive_1541ii;

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const C64DriveModel *c64_drive_model_find(const char *id);
const C64DriveModel *c64_drive_model_at(unsigned index);

typedef struct C64Drive {
    const C64DriveModel *model;
    M6502    cpu;
    Via      via1, via2;
    uint8_t  ram[C64_DRIVE_RAM_SIZE];
    uint8_t  rom[C64_DRIVE_ROM_SIZE];
    uint64_t slice_start;      /* the cycles before the CPU's `t` 0 */
    unsigned device;           /* 8-11 */
    uint8_t  c64_pulls;        /* the lines the C64 pulls (C64_LINE_*) */
    /* The mechanics. */
    C64Disk  disk;
    EmuTime  sensing_until;    /* the write protect reads 0 (a disk going in or out) */
    unsigned half_track;       /* 0: track 1 */
    uint8_t  pb;               /* VIA 2's port B outputs, as last seen */
    /* The head: where it is in its track, and what it has read. */
    uint64_t head_q;           /* the quarter cycles it has run */
    uint32_t bit;              /* the next bit under it */
    unsigned ones;             /* 1s in a row */
    unsigned count;            /* bits into the byte */
    uint8_t  shift;            /* the bits read (or left to write) */
    uint8_t  data;             /* the byte on VIA 2's port A */
    EmuTime  ready_at;         /* the next BYTE READY (EMU_TIME_NEVER: none coming) */
    bool     written;          /* bits written since c64_drive_disk_saved */
} C64Drive;

/* A drive of `model` with its DOS `rom` (16 KB), device `device`, switched on, no disk. */
void c64_drive_init(C64Drive *drive, const C64DriveModel *model, const uint8_t *rom,
                    unsigned device);
void c64_drive_fini(C64Drive *drive);

/* /RESET (the serial bus's): the CPU's and the VIAs'. */
void c64_drive_reset(C64Drive *drive);

/* The cycle it has run to. */
CORE_INLINE EmuTime c64_drive_now(const C64Drive *drive)
{
    return drive->slice_start + drive->cpu.t;
}

/* Runs it up to cycle `until` (its own). */
void c64_drive_run(C64Drive *drive, EmuTime until);

/* The lines the C64 pulls (C64_LINE_*) from now on (the drive run to now first). */
void c64_drive_set_c64_lines(C64Drive *drive, uint8_t pulls);

/* The lines low now (C64_LINE_*): the C64's pulls and the drive's. */
uint8_t c64_drive_lines(const C64Drive *drive);

/* A disk put in (`disk` taken, the one there closed), or taken out (NULL). */
void c64_drive_insert(C64Drive *drive, C64Disk *disk);

/* Whether its motor turns. */
bool c64_drive_motor(const C64Drive *drive);

/* Whether its LED is lit. */
bool c64_drive_led(const C64Drive *drive);

/* Whether something was written on the disk since the last call (then false until more
 * is). */
bool c64_drive_disk_saved(C64Drive *drive);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_DRIVE_H */
