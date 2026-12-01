/*
 * emu/disk/disk_upd765.c - The µPD765A and its drives (see disk_upd765.h).
 *
 * A command's progress is a state and the time its next step falls due
 * (`next`), each unit's seek another (`seek_next`); disk_upd_sync runs the
 * steps that are due, earliest first. Time on the disk is counted in
 * bytes (DiskClock). Bytes the controller writes are put on the track
 * when it decides them (the head cannot be anywhere else meanwhile), the
 * time checks done against the moment each byte passes the head.
 */
#include "emu/disk/disk_upd765.h"

#include <string.h>

#define TRACK            DISK_TRACK_BYTES
#define NEVER            UINT64_MAX
#define DATA_WITHIN      43u     /* MFM: a data mark this close to its ID */
#define WRITE_GAP        22u     /* MFM: gap 2's bytes after an ID before a write */
#define FIELD_LEAD       16u     /* 12 bytes 00h, A1 A1 A1 and the mark */
#define RECALIBRATE_MAX  77u     /* steps before EQUIPMENT CHECK */
#define CLOCK_FACTOR     2u      /* at 4 MHz Specify's times are doubled */
#define GAP_BYTE         0x4Eu
#define SYNC_BYTE        0xA1u

/* The IBM layout's start of a track (Format): 80 bytes 4Eh, 12 00h, C2 C2 C2 (missing
 * clocks) FC, 50 4Eh. */
#define GAP4A            80u
#define GAP1             50u
#define INDEX_SYNC       0xC2u
#define INDEX_MARK       0xFCu

enum { PHASE_COMMAND, PHASE_EXEC, PHASE_RESULT };
enum { SEEK_NONE, SEEK_RUNNING, SEEK_RECALIBRATE, SEEK_ENDED };
enum {
    S_IDLE,
    S_LOAD,          /* the head loaded at `next` */
    S_INDEX,         /* read track, format: the index at `next` */
    S_SEARCH,        /* an ID found (or the search given up) at `next` */
    S_READ,          /* byte `g` of the data assembled at `next` */
    S_READ_CRC,      /* the data field's CRC passed at `next` */
    S_WRITE,         /* write, scan: byte `count` due at `next` */
    S_SECTOR_END,    /* a sector written: it ends at `next` */
    S_FORMAT_ID,     /* format: the CPU's ID due at `next` */
    S_FORMAT_END     /* format: the index at `next` */
};

/* What a command is. */
enum {
    K_READ, K_WRITE, K_READ_TRACK, K_READ_ID, K_FORMAT, K_SCAN,
    K_RECALIBRATE, K_SENSE_INT, K_SPECIFY, K_SENSE_DRIVE, K_SEEK, K_INVALID
};

typedef void (*StartFn)(DiskUpd765 *f, EmuTime now);

struct DiskUpdCommand {
    uint8_t mask, value;
    uint8_t length;               /* its bytes, the first included */
    uint8_t kind;                 /* K_* */
    bool    to_cpu;               /* its execution phase gives the CPU data */
    StartFn start;
};

/* Command bits. */
#define CMD_MT      0x80u        /* multi-track */
#define CMD_MF      0x40u        /* MFM */
#define CMD_SK      0x20u        /* skip the other data mark */
#define CMD_DELETED 0x08u        /* read/write deleted data */

/* The bytes of a sector command after the first. */
enum { B_UNIT = 1, B_C, B_H, B_R, B_N, B_EOT, B_GPL, B_DTL };
/* ... and of Format. */
enum { F_N = 2, F_SC, F_GPL, F_FILL };

/* ---- Drives and time ------------------------------------------------------------- */

typedef DiskByte Byte;

static EmuTime time_of(const DiskUpd765 *f, Byte g)
{
    return disk_time_of(&f->clock, g);
}

static Byte byte_from(const DiskUpd765 *f, EmuTime t)
{
    return disk_byte_from(&f->clock, t);
}

static DiskDrive *current(DiskUpd765 *f)
{
    return &f->drives[f->drive];
}

static bool drive_ready(const DiskUpd765 *f, unsigned drive)
{
    return f->motor && f->attached[drive] && disk_present(&f->drives[drive].disk);
}

/* The drive's TRACK 0 signal. */
static bool track0(const DiskUpd765 *f, unsigned drive)
{
    return f->attached[drive] && f->drives[drive].cylinder == 0;
}

static uint8_t disk_byte(DiskUpd765 *f, Byte g)
{
    DiskDrive *d = current(f);
    return disk_head_read(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK));
}

static void disk_put(DiskUpd765 *f, Byte g, uint8_t value, bool clockless)
{
    DiskDrive *d = current(f);
    if (disk_track(&d->disk, d->cylinder, f->side) != NULL) {
        disk_write(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK), value, clockless);
    }
}

/* Puts `count` bytes `value` from `g`, the CRC through them; returns the byte after. */
static Byte put_run(DiskUpd765 *f, Byte g, uint8_t value, unsigned count, bool clockless)
{
    while (count-- > 0) {
        disk_put(f, g++, value, clockless);
        f->crc = disk_crc(f->crc, value);
    }
    return g;
}

/* 12 bytes 00h, A1 A1 A1 (the CRC preset before) and `mark`, from `g`. */
static Byte put_field_lead(DiskUpd765 *f, Byte g, uint8_t mark)
{
    g = put_run(f, g, 0x00, 12, false);
    f->crc = 0xFFFFu;
    g = put_run(f, g, SYNC_BYTE, 3, true);
    return put_run(f, g, mark, 1, false);
}

static Byte put_crc(DiskUpd765 *f, Byte g)
{
    uint16_t crc = f->crc;
    disk_put(f, g, (uint8_t)(crc >> 8), false);
    disk_put(f, g + 1u, (uint8_t)crc, false);
    return g + 2u;
}

/* A sector's length by its size code (above 7: 7's). */
static unsigned sector_length(uint8_t n)
{
    return (unsigned)disk_sector_length(n);
}

/* The bytes a sector command moves: 128 << N, DTL's with N 0. */
static unsigned transfer_length(const DiskUpd765 *f)
{
    uint8_t n = f->command[B_N];
    return n == 0 && f->command[B_DTL] < 128u ? f->command[B_DTL] : sector_length(n);
}

/* ---- Phases ------------------------------------------------------------------------ */

static void to_command_phase(DiskUpd765 *f)
{
    f->phase = PHASE_COMMAND;
    f->command_count = 0;
    f->kind = NULL;
}

static void to_result(DiskUpd765 *f, const uint8_t *bytes, unsigned length)
{
    memcpy(f->result, bytes, length);
    f->result_length = length;
    f->result_count = 0;
    f->phase = PHASE_RESULT;
    f->rqm = false;
    f->state = S_IDLE;
}

/* ST0's unit and head. */
static uint8_t unit_bits(const DiskUpd765 *f)
{
    return (uint8_t)(f->unit | (f->command[B_UNIT] & 0x04u));
}

/* A sector command ends at `t`: ST0-ST2 and C, H, R, N. */
static void end_command(DiskUpd765 *f, EmuTime t, uint8_t st0, uint8_t st1, uint8_t st2)
{
    uint8_t r[7];
    f->st[0] = (uint8_t)(st0 | unit_bits(f));
    f->st[1] |= st1;
    f->st[2] |= st2;
    r[0] = f->st[0];
    r[1] = f->st[1];
    r[2] = f->st[2];
    if (f->kind->kind == K_FORMAT) {
        memcpy(r + 3, f->format_id, 4);
    } else {
        r[3] = f->command[B_C];
        r[4] = f->command[B_H];
        r[5] = f->command[B_R];
        r[6] = f->command[B_N];
    }
    f->loaded_until = t + f->unload_time;
    to_result(f, r, 7);
}

static void abnormal(DiskUpd765 *f, EmuTime t, uint8_t st1, uint8_t st2)
{
    end_command(f, t, DISK_UPD_ST0_ABNORMAL, st1, st2);
}

/* ---- Searching IDs -------------------------------------------------------------- */

static uint16_t id_crc(const uint8_t id[4])
{
    uint16_t crc = disk_crc(DISK_CRC_AFTER_SYNC, DISK_MARK_ID);
    unsigned i;
    for (i = 0; i < 4; i++) {
        crc = disk_crc(crc, id[i]);
    }
    return crc;
}

static bool id_crc_good(const DiskUpd765 *f)
{
    return id_crc(f->id) == (uint16_t)((f->id[4] << 8) | f->id[5]);
}

/* Whether the ID read is the sector the command wants (C, H, R and N); a
 * C of another cylinder noted in ST2. */
static bool id_wanted(DiskUpd765 *f)
{
    uint8_t kind = f->kind->kind;
    if (kind == K_READ_ID || kind == K_READ_TRACK) {
        return true;
    }
    f->st[2] &= (uint8_t)~(DISK_UPD_ST2_WRONG_CYL | DISK_UPD_ST2_BAD_CYL);
    if (f->id[0] != f->command[B_C]) {
        f->st[2] |= f->id[0] == 0xFFu ? DISK_UPD_ST2_WRONG_CYL | DISK_UPD_ST2_BAD_CYL
                                      : DISK_UPD_ST2_WRONG_CYL;
        return false;
    }
    return f->id[1] == f->command[B_H] && f->id[2] == f->command[B_R] &&
           f->id[3] == f->command[B_N];
}

/* From byte `from` on, the next ID the command wants, `g` the byte after
 * its CRC and `next` when that passes; with none by the deadline `found`
 * is false (state S_SEARCH either way). With FM asked for, nothing is
 * found: disks are MFM. */
static void search(DiskUpd765 *f, Byte from)
{
    DiskDrive *d = current(f);
    Byte g = from;
    f->state = S_SEARCH;
    while (g < f->deadline && (f->command[0] & CMD_MF)) {
        uint8_t mark;
        Byte within = CORE_MIN(f->deadline - g, (Byte)TRACK);
        long found = disk_find_mark(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK),
                                    (unsigned)within, &mark);
        unsigned i;
        if (found < 0) {
            g += within;
            continue;
        }
        g += (Byte)found;
        if (mark != DISK_MARK_ID) {
            continue;
        }
        for (i = 0; i < 6; i++) {
            f->id[i] = disk_byte(f, g + i);
        }
        g += 6;
        if (g > f->deadline) {
            break;
        }
        f->seen_id = true;
        if (!id_wanted(f)) {
            continue;
        }
        if (!id_crc_good(f) && f->kind->kind != K_READ_ID && f->kind->kind != K_READ_TRACK) {
            f->bad_id = true;                                  /* the search goes on */
            continue;
        }
        f->g = g;
        f->next = time_of(f, g);
        f->found = true;
        return;
    }
    f->g = f->deadline;
    f->next = time_of(f, f->deadline);
    f->found = false;
}

/* A search over two index pulses from byte `g`. */
static void start_search(DiskUpd765 *f, Byte g)
{
    f->deadline = disk_index_after(g) + TRACK;
    search(f, g);
}

/* The search gave up: no ID at all, or none of the wanted. */
static void not_found(DiskUpd765 *f, EmuTime t)
{
    if (!f->seen_id) {
        abnormal(f, t, DISK_UPD_ST1_NO_MARK, 0);
    } else {
        abnormal(f, t,
                 (uint8_t)(DISK_UPD_ST1_NO_DATA | (f->bad_id ? DISK_UPD_ST1_DATA_ERR : 0u)), 0);
    }
}

/* After the ID at `g`: its data mark within DATA_WITHIN bytes; `g` its first data byte.
 * False if there is none (MISSING ADDRESS MARK, MISSING DATA MARK). */
static bool find_data(DiskUpd765 *f)
{
    DiskDrive *d = current(f);
    uint8_t mark;
    long found = disk_find_mark(&d->disk, d->cylinder, f->side, (unsigned)(f->g % TRACK),
                                DATA_WITHIN, &mark);
    if (found < 0 || (mark & 0xFCu) != 0xF8u) {
        return false;
    }
    f->g += (Byte)found;
    f->deleted = mark == DISK_MARK_DELETED || mark == 0xF9u;
    f->crc = disk_crc(DISK_CRC_AFTER_SYNC, mark);
    return true;
}

/* ---- Sector commands: the sector after one ----------------------------------------- */

/* Whether the command wants the deleted mark. */
static bool wants_deleted(const DiskUpd765 *f)
{
    return (f->command[0] & CMD_DELETED) != 0;
}

/* The next sector of a read, write or scan from `g` at `t`, by `step`
 * sectors: past EOT the next head with MT, else the end (no terminal
 * count on the +3: END OF CYLINDER). */
static void next_sector(DiskUpd765 *f, EmuTime t, unsigned step)
{
    if (f->command[B_R] >= f->command[B_EOT]) {
        if ((f->command[0] & CMD_MT) && !(f->command[B_UNIT] & 0x04u)) {
            f->command[B_UNIT] |= 0x04u;
            f->command[B_H] ^= 1u;
            f->command[B_R] = 1;
            f->side = f->heads[f->drive] > 1u ? 1u : 0u;
        } else {
            abnormal(f, t, DISK_UPD_ST1_END, 0);
            return;
        }
    } else {
        f->command[B_R] = (uint8_t)(f->command[B_R] + step);
    }
    start_search(f, f->g);
}

/* A sector read or scanned whole (its CRC good) at `t`. */
static void sector_done(DiskUpd765 *f, EmuTime t)
{
    if (f->deleted != wants_deleted(f)) {
        /* the other mark, read: CONTROL MARK, and the command stops there */
        end_command(f, t, f->command[B_R] < f->command[B_EOT] ? DISK_UPD_ST0_ABNORMAL : 0u, 0,
                    DISK_UPD_ST2_CONTROL);
        return;
    }
    next_sector(f, t, f->kind->kind == K_SCAN ? CORE_MAX(f->command[B_DTL], 1u) : 1u);
}

/* ---- Reading ---------------------------------------------------------------------------- */

/* A byte for the CPU; OVERRUN if it had not taken the last. */
static bool give(DiskUpd765 *f, EmuTime t, uint8_t value)
{
    if (f->rqm) {
        abnormal(f, t, DISK_UPD_ST1_OVERRUN, 0);
        return false;
    }
    f->data = value;
    f->rqm = true;
    return true;
}

static void start_data(DiskUpd765 *f)
{
    f->count = 0;
    f->length = sector_length(f->kind->kind == K_READ_TRACK ? f->command[B_N] : f->id[3]);
    if (f->kind->kind == K_SCAN) {
        f->state = S_WRITE;                                    /* the CPU's bytes compared */
        f->st[2] |= DISK_UPD_ST2_SCAN_HIT;
        f->rqm = true;
        f->next = time_of(f, f->g + 1u);
        return;
    }
    f->state = S_READ;
    f->next = time_of(f, f->g + 1u);
}

/* The ID found (S_SEARCH due) at `t`. */
static void id_found(DiskUpd765 *f, EmuTime t)
{
    uint8_t kind = f->kind->kind;
    if (!f->found) {
        not_found(f, t);
        return;
    }
    if (kind == K_READ_ID) {
        memcpy(f->command + B_C, f->id, 4);
        end_command(f, t, id_crc_good(f) ? 0u : DISK_UPD_ST0_ABNORMAL,
                    id_crc_good(f) ? 0u : DISK_UPD_ST1_DATA_ERR, 0);
        return;
    }
    if (kind == K_READ_TRACK) {
        if (f->id[0] != f->command[B_C] || f->id[1] != f->command[B_H] ||
            f->id[2] != f->command[B_R] || f->id[3] != f->command[B_N]) {
            f->st[1] |= DISK_UPD_ST1_NO_DATA;                  /* noted; read anyway */
        }
        if (!id_crc_good(f)) {
            f->st[1] |= DISK_UPD_ST1_DATA_ERR;
        }
    }
    if (kind == K_WRITE) {
        f->deleted = wants_deleted(f);
        f->g += WRITE_GAP;
        f->g = put_field_lead(f, f->g, wants_deleted(f) ? DISK_MARK_DELETED
                              : DISK_MARK_DATA);
        f->count = 0;
        f->length = sector_length(f->id[3]);
        f->state = S_WRITE;
        f->rqm = true;
        f->next = time_of(f, f->g);
        return;
    }
    if (!find_data(f)) {
        abnormal(f, t, DISK_UPD_ST1_NO_MARK, DISK_UPD_ST2_NO_DATA_MARK);
        return;
    }
    if (f->deleted != wants_deleted(f) && (f->command[0] & CMD_SK) && kind != K_READ_TRACK) {
        f->st[2] |= DISK_UPD_ST2_CONTROL;                      /* skipped */
        next_sector(f, t, 1);
        return;
    }
    start_data(f);
}

/* The data field's byte `g` assembled at `t`: to the CPU while the
 * command moves bytes (the rest of a short transfer only through the
 * CRC). */
static void read_byte(DiskUpd765 *f, EmuTime t)
{
    uint8_t value = disk_byte(f, f->g);
    unsigned moved = f->kind->kind == K_READ_TRACK ? f->length : transfer_length(f);
    f->crc = disk_crc(f->crc, value);
    if (f->count < moved && !give(f, t, value)) {
        return;
    }
    f->g++;
    f->count++;
    if (f->count < f->length) {
        f->next = time_of(f, f->g + 1u);
    } else {
        f->state = S_READ_CRC;
        f->next = time_of(f, f->g + 2u);
    }
}

static void read_crc(DiskUpd765 *f, EmuTime t)
{
    uint16_t stored = (uint16_t)((disk_byte(f, f->g) << 8) | disk_byte(f, f->g + 1u));
    bool good = stored == f->crc;
    f->g += 2;
    if (f->rqm) {
        abnormal(f, t, DISK_UPD_ST1_OVERRUN, 0);               /* the last byte not taken */
        return;
    }
    if (f->kind->kind == K_READ_TRACK) {
        if (!good) {
            f->st[1] |= DISK_UPD_ST1_DATA_ERR;                 /* noted; read track goes on */
            f->st[2] |= DISK_UPD_ST2_DATA_ERR;
        }
        f->command[B_R]++;
        if (++f->sectors >= f->command[B_EOT]) {
            end_command(f, t, 0, 0, 0);
            return;
        }
        search(f, f->g);
        return;
    }
    if (!good) {
        abnormal(f, t, DISK_UPD_ST1_DATA_ERR, DISK_UPD_ST2_DATA_ERR);
        return;
    }
    sector_done(f, t);
}

/* ---- Writing and scanning ------------------------------------------------------------ */

/* The CPU's byte for a write or scan, or none in time: OVERRUN. */
static void byte_due(DiskUpd765 *f, EmuTime t)
{
    if (f->rqm) {
        f->rqm = false;
        abnormal(f, t, DISK_UPD_ST1_OVERRUN, 0);
    }
}

/* Write data: the CPU's byte `value` goes to the sector; past the bytes the
 * command moves (N 0: DTL's), 00h to the sector's end; then the CRC and a
 * 4Eh, and the sector ends when they pass. */
static void write_byte(DiskUpd765 *f, uint8_t value)
{
    unsigned moved = transfer_length(f);
    f->rqm = false;
    disk_put(f, f->g, value, false);
    f->crc = disk_crc(f->crc, value);
    f->g++;
    f->count++;
    if (f->count >= moved && f->count < f->length) {
        f->g = put_run(f, f->g, 0x00, f->length - f->count, false);
        f->count = f->length;
    }
    if (f->count < f->length) {
        f->rqm = true;
        f->next = time_of(f, f->g);
        return;
    }
    f->g = put_crc(f, f->g);
    disk_put(f, f->g++, GAP_BYTE, false);
    f->state = S_SECTOR_END;
    f->next = time_of(f, f->g);
}

/* Scan: the CPU's byte `value` against the sector's (FFh matches any). */
static void scan_byte(DiskUpd765 *f, uint8_t value)
{
    uint8_t on_disk = disk_byte(f, f->g), type = f->command[0] & 0x0Cu;
    bool satisfied = value == 0xFFu || (type == 0x00u ? on_disk == value
                                        : type == 0x08u ? on_disk <= value
                                                        : on_disk >= value);
    f->rqm = false;
    if (value != 0xFFu && on_disk != value) {
        f->st[2] &= (uint8_t)~DISK_UPD_ST2_SCAN_HIT;
    }
    if (!satisfied) {
        f->st[2] |= DISK_UPD_ST2_SCAN_NOT;
    }
    f->crc = disk_crc(f->crc, on_disk);
    f->g++;
    f->count++;
    if (f->count < f->length) {
        f->rqm = true;
        f->next = time_of(f, f->g + 1u);
        return;
    }
    f->state = S_SECTOR_END;
    f->next = time_of(f, f->g + 2u);
}

/* A scanned sector ends: satisfied, the command ends; else the next one
 * (none left: SCAN NOT SATISFIED). */
static void scan_done(DiskUpd765 *f, EmuTime t)
{
    uint16_t stored = (uint16_t)((disk_byte(f, f->g) << 8) | disk_byte(f, f->g + 1u));
    if (stored != f->crc) {
        f->st[1] |= DISK_UPD_ST1_DATA_ERR;                     /* noted, as the chip does */
        f->st[2] |= DISK_UPD_ST2_DATA_ERR;
    }
    f->g += 2;
    if (!(f->st[2] & DISK_UPD_ST2_SCAN_NOT)) {
        end_command(f, t, 0, 0, 0);
        return;
    }
    if (f->command[B_R] >= f->command[B_EOT]) {
        end_command(f, t, 0, 0, 0);
        return;
    }
    f->st[2] &= (uint8_t)~DISK_UPD_ST2_SCAN_NOT;
    sector_done(f, t);
}

/* ---- Format -------------------------------------------------------------------------- */

/* Format at the index: the track's start, then the first ID asked for. */
static void format_start(DiskUpd765 *f)
{
    Byte g = f->g;
    g = put_run(f, g, GAP_BYTE, GAP4A, false);
    g = put_run(f, g, 0x00, 12, false);
    g = put_run(f, g, INDEX_SYNC, 3, true);
    g = put_run(f, g, INDEX_MARK, 1, false);
    f->g = put_run(f, g, GAP_BYTE, GAP1, false);
    f->sectors = 0;
    f->count = 0;
    f->rqm = true;
    f->state = S_FORMAT_ID;
    f->next = time_of(f, f->g + FIELD_LEAD);           /* when its C is written */
}

/* Format: the ID's 4 bytes given, the sector is written: its ID, gap 2,
 * its data (the filler byte), gap 3; then the next ID asked for, or 4Eh
 * to the index. */
static void format_sector(DiskUpd765 *f)
{
    unsigned i;
    Byte g = put_field_lead(f, f->g, DISK_MARK_ID);
    for (i = 0; i < 4; i++) {
        g = put_run(f, g, f->format_id[i], 1, false);
    }
    g = put_crc(f, g);
    g = put_run(f, g, GAP_BYTE, WRITE_GAP, false);
    g = put_field_lead(f, g, DISK_MARK_DATA);
    g = put_run(f, g, f->command[F_FILL], sector_length(f->command[F_N]), false);
    g = put_crc(f, g);
    f->g = put_run(f, g, GAP_BYTE, f->command[F_GPL], false);
    if (++f->sectors < f->command[F_SC]) {
        f->count = 0;
        f->rqm = true;
        f->next = time_of(f, f->g + FIELD_LEAD);
        return;
    }
    g = disk_index_from(f->g);
    put_run(f, f->g, GAP_BYTE, (unsigned)(g - f->g), false);
    f->g = g;
    f->state = S_FORMAT_END;
    f->next = time_of(f, g);
}

/* ---- The state machine --------------------------------------------------------------- */

static void loaded(DiskUpd765 *f, EmuTime t)
{
    uint8_t kind = f->kind->kind;
    Byte g = byte_from(f, t);
    f->seen_id = f->bad_id = false;
    if (kind == K_READ_TRACK || kind == K_FORMAT) {
        f->g = disk_index_from(g);
        f->state = S_INDEX;
        f->next = time_of(f, f->g);
        return;
    }
    start_search(f, g);
}

static void advance(DiskUpd765 *f)
{
    EmuTime t = f->next;
    switch (f->state) {
    case S_LOAD:
        loaded(f, t);
        break;
    case S_INDEX:
        if (f->kind->kind == K_FORMAT) {
            format_start(f);
        } else {
            f->sectors = 0;
            f->deadline = f->g + 2u * TRACK;
            search(f, f->g);
        }
        break;
    case S_SEARCH:
        id_found(f, t);
        break;
    case S_READ:
        read_byte(f, t);
        break;
    case S_READ_CRC:
        read_crc(f, t);
        break;
    case S_WRITE:
    case S_FORMAT_ID:
        byte_due(f, t);
        break;
    case S_SECTOR_END:
        if (f->kind->kind == K_SCAN) {
            scan_done(f, t);
        } else {
            sector_done(f, t);
        }
        break;
    case S_FORMAT_END:
        end_command(f, t, 0, 0, 0);
        break;
    default:
        f->state = S_IDLE;
        break;
    }
}

/* ---- Seeks ----------------------------------------------------------------------------- */

static void seek_end(DiskUpd765 *f, unsigned unit, uint8_t st0)
{
    f->seek[unit] = SEEK_ENDED;
    f->seek_st0[unit] = (uint8_t)(DISK_UPD_ST0_SEEK_END | st0 | unit);
}

/* Unit `unit`'s next step of its seek or recalibrate, due at `t`. */
static void seek_step(DiskUpd765 *f, unsigned unit, EmuTime t)
{
    unsigned drive = unit & 1u;
    DiskDrive *d = &f->drives[drive];
    if (f->attached[drive] && !drive_ready(f, drive)) {
        seek_end(f, unit, DISK_UPD_ST0_ABNORMAL | DISK_UPD_ST0_NOT_READY);
        return;
    }
    if (f->seek[unit] == SEEK_RECALIBRATE) {
        if (track0(f, drive)) {
            f->pcn[unit] = 0;
            seek_end(f, unit, 0);
            return;
        }
        if (f->seek_steps[unit] == 0) {
            seek_end(f, unit, DISK_UPD_ST0_ABNORMAL | DISK_UPD_ST0_EQUIPMENT);
            return;
        }
        f->seek_steps[unit]--;
        d->cylinder -= d->cylinder > 0 ? 1u : 0u;
    } else {
        if (f->pcn[unit] == f->ncn[unit]) {
            seek_end(f, unit, 0);
            return;
        }
        if (f->pcn[unit] < f->ncn[unit]) {
            f->pcn[unit]++;
            d->cylinder = CORE_MIN(d->cylinder + 1u, (unsigned)f->last_cylinder[drive]);
        } else {
            f->pcn[unit]--;
            d->cylinder -= d->cylinder > 0 ? 1u : 0u;
        }
    }
    f->seek_next[unit] = t + f->step_time;
}

static bool seeking(const DiskUpd765 *f, unsigned unit)
{
    return f->seek[unit] == SEEK_RUNNING || f->seek[unit] == SEEK_RECALIBRATE;
}

void disk_upd_sync(DiskUpd765 *f, EmuTime now)
{
    for (;;) {
        EmuTime soonest = f->state != S_IDLE ? f->next : NEVER;
        unsigned unit, which = DISK_UPD_UNITS;
        for (unit = 0; unit < DISK_UPD_UNITS; unit++) {
            if (seeking(f, unit) && f->seek_next[unit] < soonest) {
                soonest = f->seek_next[unit];
                which = unit;
            }
        }
        if (soonest > now) {
            return;
        }
        if (which < DISK_UPD_UNITS) {
            seek_step(f, which, soonest);
        } else {
            advance(f);
        }
    }
}

/* ---- Commands -------------------------------------------------------------------------- */

/* The unit and head of a command's second byte; the drive (US0) and its side. */
static void select_unit(DiskUpd765 *f)
{
    f->unit = f->command[B_UNIT] & 3u;
    f->drive = f->unit & 1u;
    f->side = f->heads[f->drive] > 1u ? (f->command[B_UNIT] >> 2) & 1u : 0u;
}

/* Read, write, read track, read ID, format, scan: the drive ready (and
 * writable for a write), the head loaded, then the search. */
static void start_transfer(DiskUpd765 *f, EmuTime now)
{
    uint8_t kind = f->kind->kind;
    select_unit(f);
    f->st[0] = f->st[1] = f->st[2] = 0;
    f->rqm = false;
    f->phase = PHASE_EXEC;
    if (!drive_ready(f, f->drive)) {
        end_command(f, now, DISK_UPD_ST0_ABNORMAL | DISK_UPD_ST0_NOT_READY, 0, 0);
        return;
    }
    if ((kind == K_WRITE || kind == K_FORMAT) && current(f)->disk.write_protected) {
        abnormal(f, now, DISK_UPD_ST1_PROTECTED, 0);
        return;
    }
    memset(f->format_id, 0, sizeof f->format_id);
    f->state = S_LOAD;
    f->next = now < f->loaded_until ? now : now + f->load_time;
    disk_upd_sync(f, now);
}

static void start_seek(DiskUpd765 *f, EmuTime now)
{
    unsigned unit = f->command[B_UNIT] & 3u;
    to_command_phase(f);
    if (seeking(f, unit)) {
        return;
    }
    f->ncn[unit] = f->command[2];
    f->seek[unit] = SEEK_RUNNING;
    f->seek_next[unit] = now;
    disk_upd_sync(f, now);
}

static void start_recalibrate(DiskUpd765 *f, EmuTime now)
{
    unsigned unit = f->command[B_UNIT] & 3u;
    to_command_phase(f);
    if (seeking(f, unit)) {
        return;
    }
    f->seek[unit] = SEEK_RECALIBRATE;
    f->seek_steps[unit] = RECALIBRATE_MAX;
    f->seek_next[unit] = now;
    disk_upd_sync(f, now);
}

static void start_invalid(DiskUpd765 *f, EmuTime now)
{
    static const uint8_t INVALID = DISK_UPD_ST0_INVALID;
    CORE_UNUSED(now);
    to_result(f, &INVALID, 1);
}

/* An ended seek's ST0 (its head bit 0) and PCN; with none, invalid. */
static void start_sense_int(DiskUpd765 *f, EmuTime now)
{
    unsigned unit;
    for (unit = 0; unit < DISK_UPD_UNITS; unit++) {
        if (f->seek[unit] == SEEK_ENDED) {
            uint8_t r[2];
            r[0] = f->seek_st0[unit];
            r[1] = f->pcn[unit];
            f->seek[unit] = SEEK_NONE;
            to_result(f, r, 2);
            return;
        }
    }
    start_invalid(f, now);
}

static void start_sense_drive(DiskUpd765 *f, EmuTime now)
{
    const DiskDrive *d;
    uint8_t st3;
    CORE_UNUSED(now);
    select_unit(f);
    d = current(f);
    st3 = (uint8_t)(f->command[B_UNIT] & 0x07u);
    /* a drive with no disk says it is protected; no drive says nothing (how +3DOS finds B) */
    st3 |= f->attached[f->drive] && (!disk_present(&d->disk) || d->disk.write_protected)
               ? DISK_UPD_ST3_PROTECTED : 0u;
    st3 |= drive_ready(f, f->drive) ? DISK_UPD_ST3_READY : 0u;
    st3 |= track0(f, f->drive) ? DISK_UPD_ST3_TRACK0 : 0u;
    f->st[3] = st3;
    to_result(f, &st3, 1);
}

static void start_specify(DiskUpd765 *f, EmuTime now)
{
    uint32_t ms = f->clock.ms * CLOCK_FACTOR;
    unsigned hut = f->command[1] & 0x0Fu, hlt = f->command[2] >> 1;
    CORE_UNUSED(now);
    f->step_time = (16u - (f->command[1] >> 4)) * ms;
    f->unload_time = (hut != 0 ? hut * 16u : 256u) * ms;
    f->load_time = (hlt != 0 ? hlt * 2u : 256u) * ms;
    to_command_phase(f);
}

static const struct DiskUpdCommand COMMANDS[] = {
    { 0x1F, 0x06, 9, K_READ, true, start_transfer },          /* read data */
    { 0x1F, 0x0C, 9, K_READ, true, start_transfer },          /* read deleted data */
    { 0x3F, 0x05, 9, K_WRITE, false, start_transfer },        /* write data */
    { 0x3F, 0x09, 9, K_WRITE, false, start_transfer },        /* write deleted data */
    { 0x9F, 0x02, 9, K_READ_TRACK, true, start_transfer },
    { 0xBF, 0x0A, 2, K_READ_ID, true, start_transfer },
    { 0xBF, 0x0D, 6, K_FORMAT, false, start_transfer },
    { 0x1F, 0x11, 9, K_SCAN, false, start_transfer },         /* equal */
    { 0x1F, 0x19, 9, K_SCAN, false, start_transfer },         /* low or equal */
    { 0x1F, 0x1D, 9, K_SCAN, false, start_transfer },         /* high or equal */
    { 0xFF, 0x07, 2, K_RECALIBRATE, false, start_recalibrate },
    { 0xFF, 0x08, 1, K_SENSE_INT, false, start_sense_int },
    { 0xFF, 0x03, 3, K_SPECIFY, false, start_specify },
    { 0xFF, 0x04, 2, K_SENSE_DRIVE, false, start_sense_drive },
    { 0xFF, 0x0F, 3, K_SEEK, false, start_seek },
    { 0x00, 0x00, 1, K_INVALID, false, start_invalid },       /* anything else */
};

static const struct DiskUpdCommand *command_of(uint8_t first)
{
    const struct DiskUpdCommand *c = COMMANDS;
    while ((first & c->mask) != c->value) {
        c++;
    }
    return c;
}

/* ---- The ports ------------------------------------------------------------------------- */

uint8_t disk_upd_read_status(DiskUpd765 *f, EmuTime now)
{
    uint8_t msr = 0;
    unsigned unit;
    disk_upd_sync(f, now);
    for (unit = 0; unit < DISK_UPD_UNITS; unit++) {
        msr |= seeking(f, unit) ? (uint8_t)(1u << unit) : 0u;
    }
    switch (f->phase) {
    case PHASE_COMMAND:
        msr |= DISK_UPD_MSR_RQM | (f->command_count > 0 ? DISK_UPD_MSR_BUSY : 0u);
        break;
    case PHASE_EXEC:
        msr |= DISK_UPD_MSR_BUSY | DISK_UPD_MSR_EXEC;
        msr |= f->rqm ? DISK_UPD_MSR_RQM : 0u;
        msr |= f->kind->to_cpu ? DISK_UPD_MSR_DIO : 0u;
        break;
    default:
        msr |= DISK_UPD_MSR_RQM | DISK_UPD_MSR_DIO | DISK_UPD_MSR_BUSY;
        break;
    }
    return msr;
}

uint8_t disk_upd_read_data(DiskUpd765 *f, EmuTime now)
{
    disk_upd_sync(f, now);
    if (f->phase == PHASE_RESULT) {
        uint8_t value = f->result[f->result_count++];
        if (f->result_count >= f->result_length) {
            to_command_phase(f);
        }
        return value;
    }
    if (f->phase == PHASE_EXEC && f->rqm && f->kind->to_cpu) {
        f->rqm = false;
    }
    return f->data;
}

void disk_upd_write_data(DiskUpd765 *f, uint8_t value, EmuTime now)
{
    disk_upd_sync(f, now);
    if (f->phase == PHASE_EXEC) {
        if (!f->rqm || f->kind->to_cpu) {
            return;
        }
        if (f->state == S_FORMAT_ID) {
            f->format_id[f->count++] = value;
            f->rqm = f->count < 4u;
            if (f->count == 4u) {
                format_sector(f);
            }
        } else if (f->kind->kind == K_SCAN) {
            scan_byte(f, value);
        } else {
            write_byte(f, value);
        }
        return;
    }
    if (f->phase != PHASE_COMMAND) {
        return;
    }
    if (f->command_count == 0) {
        f->kind = command_of(value);
    }
    f->command[f->command_count++] = value;
    if (f->command_count >= f->kind->length) {
        f->kind->start(f, now);
    }
}

void disk_upd_set_motor(DiskUpd765 *f, bool on, EmuTime now)
{
    disk_upd_sync(f, now);
    f->motor = on;
}

/* ---- Set up ---------------------------------------------------------------------------- */

void disk_upd_init(DiskUpd765 *f, uint32_t cpu_hz, const DiskUpdDrive drives[DISK_UPD_DRIVES])
{
    unsigned i;
    memset(f, 0, sizeof *f);
    disk_clock_init(&f->clock, cpu_hz);
    for (i = 0; i < DISK_UPD_DRIVES; i++) {
        f->heads[i] = drives[i].heads;
        f->last_cylinder[i] = drives[i].last_cylinder;
        f->attached[i] = drives[i].built_in;
    }
    disk_upd_reset(f, 0);
}

void disk_upd_fini(DiskUpd765 *f)
{
    unsigned i;
    for (i = 0; i < DISK_UPD_DRIVES; i++) {
        disk_free(&f->drives[i].disk);
    }
}

void disk_upd_reset(DiskUpd765 *f, EmuTime now)
{
    uint32_t ms = f->clock.ms * CLOCK_FACTOR;
    unsigned unit;
    to_command_phase(f);
    f->state = S_IDLE;
    f->rqm = false;
    f->data = 0;
    f->motor = false;
    f->loaded_until = now;
    f->step_time = 16u * ms;
    f->unload_time = 240u * ms;
    f->load_time = 254u * ms;
    memset(f->st, 0, sizeof f->st);
    for (unit = 0; unit < DISK_UPD_UNITS; unit++) {
        f->pcn[unit] = f->ncn[unit] = 0;
        f->seek[unit] = SEEK_NONE;
    }
}

void disk_upd_insert(DiskUpd765 *f, unsigned drive, Disk *disk)
{
    DiskDrive *d = &f->drives[drive % DISK_UPD_DRIVES];
    disk_free(&d->disk);
    f->attached[drive % DISK_UPD_DRIVES] = true;
    d->disk = *disk;
    memset(disk, 0, sizeof *disk);
}

void disk_upd_set_drive(DiskUpd765 *f, unsigned drive, const DiskUpdDrive *kind)
{
    drive %= DISK_UPD_DRIVES;
    f->heads[drive] = kind->heads;
    f->last_cylinder[drive] = kind->last_cylinder;
}

void disk_upd_eject(DiskUpd765 *f, unsigned drive)
{
    disk_free(&f->drives[drive % DISK_UPD_DRIVES].disk);
}
