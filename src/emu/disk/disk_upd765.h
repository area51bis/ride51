/*
 * emu/disk/disk_upd765.h - The µPD765A floppy disk controller and its two
 * drives, as the Spectrum +3 and the Amstrad CPC 6128 have them (D-080
 * step 2, D-083).
 *
 * As both wire it (the +3 copied the CPC's): clocked at 4 MHz (Specify's
 * times doubled), in
 * non-DMA mode (the CPU polls the main status register and moves every
 * byte), no terminal count (a read or write runs to its EOT sector and
 * ends with END OF CYLINDER and abnormal termination, which +3DOS
 * and AMSDOS expect), no interrupt line (Sense interrupt status is
 * polled), only US0 decoded (units 2 and 3 are drives 0 and 1, each with
 * its own PCN). The drives are the machine's (DiskUpdDrive): drive A the
 * built-in 3" one (one head, 42 cylinders), drive B a second one (the
 * +3's of two heads and 83 cylinders, the CPC's FD-1 as drive A),
 * attached once a disk is put in it (as a real machine has none until one
 * is plugged in: +3DOS finds it at its start); one motor line for both
 * (the +3's 1FFDh bit 3, the CPC's FA7Eh bit 0). A drive is ready
 * with its motor on and a disk in; a drive not attached never is, and
 * never reaches track 0.
 *
 * Lazy, as disk_wd1793: its state is a function of time, brought up to the
 * time of each access; the disk turns at 300 rpm (a byte every 32 µs),
 * so data comes at the real rate (a byte not read before the next one
 * arrives, or not written before its place passes, is OVERRUN), sectors
 * are found where they are around the track, and steps take their time.
 *
 * Commands, as NEC's datasheet gives them: Read data, Read deleted data
 * (SK, MT; a sector of the other mark: CONTROL MARK, skipped with SK,
 * else the last one read), Write data, Write deleted data, Read track
 * (from the index, EOT sectors in their order on the track), Read ID,
 * Format track (the IBM layout: index mark, IDs the CPU gives, GPL, the
 * filler byte), Scan equal / low or equal / high or equal, Recalibrate
 * (77 steps at most: EQUIPMENT CHECK), Seek, Sense interrupt status,
 * Sense drive status, Specify; others are invalid (ST0 80h). An ID is
 * looked for over two index pulses (then NO DATA, or MISSING ADDRESS MARK
 * with no ID on the track); a data mark comes within 43 bytes of its ID
 * (else MISSING ADDRESS MARK and MISSING DATA MARK); CRC errors set DATA
 * ERROR (ST1, and ST2's for the data field). Weak bytes read differently
 * each time (disk).
 *
 * Not emulated: the interrupts for a drive's READY changing (the +3
 * polls; +3DOS works without them, as on Fuse), DMA mode (the +3 has no
 * DMA), the motor's spin-up (ready at once).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_DISK_DISK_UPD765_H
#define EMU_DISK_DISK_UPD765_H

#include "emu/common/emu_clock.h"
#include "emu/disk/disk.h"

CORE_EXTERN_C_BEGIN

#define DISK_UPD_DRIVES 2
#define DISK_UPD_UNITS  4

/* Main status register. */
#define DISK_UPD_MSR_SEEKING 0x0Fu   /* bit n: unit n seeking */
#define DISK_UPD_MSR_BUSY    0x10u   /* a command under way */
#define DISK_UPD_MSR_EXEC    0x20u   /* its execution phase (non-DMA) */
#define DISK_UPD_MSR_DIO     0x40u   /* data to the CPU */
#define DISK_UPD_MSR_RQM     0x80u   /* the data register is ready */

/* Status registers. */
#define DISK_UPD_ST0_ABNORMAL  0x40u
#define DISK_UPD_ST0_INVALID   0x80u
#define DISK_UPD_ST0_SEEK_END  0x20u
#define DISK_UPD_ST0_EQUIPMENT 0x10u
#define DISK_UPD_ST0_NOT_READY 0x08u
#define DISK_UPD_ST1_END       0x80u   /* END OF CYLINDER */
#define DISK_UPD_ST1_DATA_ERR  0x20u
#define DISK_UPD_ST1_OVERRUN   0x10u
#define DISK_UPD_ST1_NO_DATA   0x04u
#define DISK_UPD_ST1_PROTECTED 0x02u
#define DISK_UPD_ST1_NO_MARK   0x01u   /* MISSING ADDRESS MARK */
#define DISK_UPD_ST2_CONTROL   0x40u   /* CONTROL MARK: the other data mark */
#define DISK_UPD_ST2_DATA_ERR  0x20u
#define DISK_UPD_ST2_WRONG_CYL 0x10u
#define DISK_UPD_ST2_SCAN_HIT  0x08u
#define DISK_UPD_ST2_SCAN_NOT  0x04u
#define DISK_UPD_ST2_BAD_CYL   0x02u
#define DISK_UPD_ST2_NO_DATA_MARK 0x01u
#define DISK_UPD_ST3_PROTECTED 0x40u
#define DISK_UPD_ST3_READY     0x20u
#define DISK_UPD_ST3_TRACK0    0x10u

/* A drive: its heads (1: side 0 always), its last cylinder, and whether
 * it is there before a disk is put in it. */
typedef struct DiskUpdDrive {
    uint8_t heads;
    uint8_t last_cylinder;
    bool    built_in;
} DiskUpdDrive;

typedef struct DiskUpd765 {
    DiskDrive drives[DISK_UPD_DRIVES];
    uint8_t  heads[DISK_UPD_DRIVES];     /* the drive's heads (1: side 0 always) */
    uint8_t  last_cylinder[DISK_UPD_DRIVES];
    bool     attached[DISK_UPD_DRIVES];
    DiskClock clock;
    bool     motor;
    /* phases */
    uint8_t  phase;                      /* command, execution, result */
    uint8_t  command[9];                 /* the bytes of the command */
    unsigned command_count;
    const struct DiskUpdCommand *kind;   /* what it is (its first byte's) */
    uint8_t  result[7];
    unsigned result_count, result_length;
    uint8_t  st[4];
    uint8_t  data;                       /* the data register */
    bool     rqm;                        /* in execution: a byte ready, or wanted */
    /* Specify (in T-states) */
    uint32_t step_time, unload_time, load_time;
    EmuTime  loaded_until;               /* the head stays loaded until then */
    /* the units: their cylinder numbers and seeks */
    uint8_t  pcn[DISK_UPD_UNITS], ncn[DISK_UPD_UNITS];
    uint8_t  seek[DISK_UPD_UNITS];       /* none, seeking, recalibrating, ended */
    uint8_t  seek_st0[DISK_UPD_UNITS];   /* an ended seek's ST0 for Sense interrupt */
    unsigned seek_steps[DISK_UPD_UNITS];   /* steps a recalibrate has left */
    EmuTime  seek_next[DISK_UPD_UNITS];
    /* the command under way */
    unsigned unit, drive, side;
    uint8_t  state;
    EmuTime  next;                       /* when its next step falls due */
    DiskByte g;                          /* the byte on the disk it is at */
    DiskByte deadline;                   /* a search's second index pulse */
    unsigned count, length;              /* bytes moved, to move */
    unsigned sectors;                    /* read track, format: sectors done */
    uint16_t crc;
    uint8_t  id[6];                      /* the last ID read */
    uint8_t  format_id[4];               /* format: the ID the CPU gives */
    bool     found;                      /* the search found what it wanted */
    bool     seen_id;                    /* the search met an ID */
    bool     bad_id;                     /* ... a wanted one with a bad CRC */
    bool     deleted;                    /* the data mark found was F8 */
} DiskUpd765;

/* A controller for a machine of `cpu_hz` with `drives` (A, B), empty. */
void disk_upd_init(DiskUpd765 *fdc, uint32_t cpu_hz, const DiskUpdDrive drives[DISK_UPD_DRIVES]);
void disk_upd_fini(DiskUpd765 *fdc);

/* The reset (the machine's): registers and phases as after power on;
 * the drives keep their heads and disks. */
void disk_upd_reset(DiskUpd765 *fdc, EmuTime now);

/* Brings the controller up to `now`. Every access does it first. */
void disk_upd_sync(DiskUpd765 *fdc, EmuTime now);

/* The ports: the main status register (2FFDh) and the data register
 * (3FFDh), as the CPU sees them at `now`. */
uint8_t disk_upd_read_status(DiskUpd765 *fdc, EmuTime now);
uint8_t disk_upd_read_data(DiskUpd765 *fdc, EmuTime now);
void    disk_upd_write_data(DiskUpd765 *fdc, uint8_t value, EmuTime now);

/* Both drives' motor (1FFDh bit 3) from `now`. */
void disk_upd_set_motor(DiskUpd765 *fdc, bool on, EmuTime now);

/* Disks in and out of drive `drive` (0, 1): takes `disk` (left empty). */
void disk_upd_insert(DiskUpd765 *fdc, unsigned drive, Disk *disk);

/* Drive `drive` made another kind (its heads and last cylinder; attached as it was): a
 * machine whose drive is the one a disk is for (the CPC's 3" or 3.5" drive). */
void disk_upd_set_drive(DiskUpd765 *fdc, unsigned drive, const DiskUpdDrive *kind);
void disk_upd_eject(DiskUpd765 *fdc, unsigned drive);

CORE_EXTERN_C_END

#endif /* EMU_DISK_DISK_UPD765_H */
