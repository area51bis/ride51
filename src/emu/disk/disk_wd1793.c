/*
 * emu/disk/disk_wd1793.c - The WD1793 and its drives (see disk_wd1793.h).
 *
 * Time on the disk is counted in bytes (DiskClock); index pulses last
 * 10 ms. A command's progress is a state and the time its next step
 * falls due (`next`); disk_wd_sync runs the steps that are due.
 */
#include "emu/disk/disk_wd1793.h"

#include "core/alloc.h"

#include <string.h>

#define TRACK         DISK_TRACK_BYTES
#define NEVER         UINT64_MAX
#define SEARCH_REVS   5u      /* index pulses before RECORD NOT FOUND */
#define UNLOAD_REVS   15u     /* index pulses idle before the head unloads */
#define SETTLE_MS     30u     /* E and V's delay at 1 MHz */
#define DATA_WITHIN   43u     /* MFM: a data mark this close to its ID */
#define WRITE_GAP     22u     /* MFM: bytes after an ID before a write starts */
#define WRITE_DRQ_AT  2u      /* ... and its first DRQ */

static const uint8_t STEP_MS[4] = { 6, 12, 20, 30 };   /* r1 r0, at 1 MHz */

enum {
    S_IDLE,
    S_STEP,          /* type I: a step at `next` */
    S_SETTLE,        /* type I: the head settled at `next`, then verify */
    S_DELAY,         /* type II/III: E's delay ends at `next` */
    S_SEARCH,        /* an ID found (or the search given up) at `next` */
    S_READ,          /* byte `g` assembled at `next` */
    S_READ_CRC,      /* the field's CRC passed at `next` */
    S_WRITE_DRQ,     /* write sector: its first DRQ at `next` */
    S_WRITE_START,   /* write sector: the first byte due at `next` */
    S_WRITE,         /* a byte written at `next` */
    S_TRACK_INDEX    /* read/write track: the index at `next` */
};

/* What the command does, by its high bits. */
#define CMD_RESTORE      0x00u
#define CMD_SEEK         0x10u
#define CMD_STEP         0x20u
#define CMD_STEP_IN      0x40u
#define CMD_STEP_OUT     0x60u
#define CMD_READ         0x80u
#define CMD_WRITE        0xA0u
#define CMD_READ_ADDRESS 0xC0u
#define CMD_READ_TRACK   0xE0u
#define CMD_WRITE_TRACK  0xF0u
#define CMD_FORCE        0xD0u

/* ---- Time on the disk ------------------------------------------------------------- */

typedef DiskByte Byte;

static EmuTime time_of(const DiskWd1793 *f, Byte g)
{
    return disk_time_of(&f->clock, g);
}

static Byte byte_from(const DiskWd1793 *f, EmuTime t)
{
    return disk_byte_from(&f->clock, t);
}

#define index_after disk_index_after
#define index_from  disk_index_from

/* Type I's commands by their high bits: Restore 00h and Seek 10h, then
 * Step, Step in, Step out by 20h. */
static uint8_t type1_kind(uint8_t command)
{
    return (command & 0xE0u) == 0 ? (uint8_t)(command & 0xF0u) : (uint8_t)(command & 0xE0u);
}

static DiskDrive *current(DiskWd1793 *f)
{
    return &f->drives[f->drive];
}

static bool has_disk(DiskWd1793 *f)
{
    return disk_present(&current(f)->disk);
}

/* The TRACK 0 input: the head at cylinder 0 of a drive there. */
static bool track0(DiskWd1793 *f)
{
    return ((f->wired >> f->drive) & 1u) && current(f)->cylinder == 0;
}

static uint8_t disk_byte(DiskWd1793 *f, Byte g)
{
    DiskDrive *d = current(f);
    return disk_head_read(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK));
}

static void disk_put(DiskWd1793 *f, Byte g, uint8_t value, bool clockless)
{
    DiskDrive *d = current(f);
    if (disk_track(&d->disk, d->cylinder, f->side) != NULL) {
        disk_write(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK), value, clockless);
    }
}

static bool index_pulse(DiskWd1793 *f, EmuTime t)
{
    return has_disk(f) && t % f->clock.rev < f->clock.rev / 20u;   /* 10 ms of 200 */
}

static bool protected_disk(DiskWd1793 *f)
{
    return !has_disk(f) || current(f)->disk.write_protected;
}

/* ---- Commands' ends ------------------------------------------------------------------ */

static void finish(DiskWd1793 *f, EmuTime t, uint8_t bits)
{
    f->status |= bits;
    f->busy = false;
    f->intrq = true;
    f->state = S_IDLE;
    f->idle_since = t;
}

bool disk_wd_head_loaded(DiskWd1793 *f, EmuTime now)
{
    Byte unload;
    if (!f->hld) {
        return false;
    }
    if (f->busy || !has_disk(f)) {
        return true;                                  /* no index pulses: never unloads */
    }
    unload = index_after(byte_from(f, f->idle_since)) + (UNLOAD_REVS - 1u) * TRACK;
    if (now >= time_of(f, unload)) {
        f->hld = false;
    }
    return f->hld;
}

/* ---- Searching IDs ------------------------------------------------------------- */

/* Whether an ID's fields are the ones the command wants. */
static bool id_wanted(const DiskWd1793 *f)
{
    uint8_t kind = f->command & 0xF0u;
    if (f->type1) {
        return f->id[0] == f->track;                           /* verify */
    }
    if (kind == CMD_READ_ADDRESS) {
        return true;
    }
    if ((f->command & 0x02u) && f->id[1] != ((f->command >> 3) & 1u)) {
        return false;                                          /* C: the side compared */
    }
    return f->id[0] == f->track && f->id[2] == f->sector;
}

/* The CRC of an ID field from its 4 bytes. */
static uint16_t id_crc(const uint8_t id[4])
{
    uint16_t crc = disk_crc(DISK_CRC_AFTER_SYNC, DISK_MARK_ID);
    unsigned i;
    for (i = 0; i < 4; i++) {
        crc = disk_crc(crc, id[i]);
    }
    return crc;
}

/* From byte `from` on, the next ID the command wants; `next` the time
 * the command goes on and `g` the byte it goes on from: a read sector's
 * first data byte (after its data mark), read address's ID's first byte,
 * the byte after the ID's CRC for verify and write sector. None by the
 * 5th index pulse: `found` false, `next` that pulse. A wanted ID with a
 * bad CRC sets CRC ERROR and the search goes on (read address takes any
 * ID, its CRC checked as it is read). */
static void search(DiskWd1793 *f, Byte from)
{
    DiskDrive *d = current(f);
    uint8_t kind = f->command & 0xE0u;
    bool read = !f->type1 && kind == CMD_READ;
    bool address = !f->type1 && (f->command & 0xF0u) == CMD_READ_ADDRESS;
    Byte g = from;
    f->state = S_SEARCH;
    f->found = false;
    if (!has_disk(f)) {
        f->next = NEVER;                                       /* no index pulses */
        return;
    }
    while (g < f->deadline && !f->fm) {
        uint8_t mark;
        Byte within = CORE_MIN(f->deadline - g, (Byte)TRACK);
        long found = disk_find_mark(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK),
                                    (unsigned)within, &mark);
        Byte id;
        unsigned i;
        if (found < 0) {
            g += within;
            continue;
        }
        g += (Byte)found;
        if (mark != DISK_MARK_ID) {
            continue;
        }
        id = g;
        for (i = 0; i < 6; i++) {
            f->id[i] = disk_byte(f, g + i);
        }
        g += 6;
        if (g > f->deadline || !id_wanted(f)) {
            continue;
        }
        if (address) {
            g = id;
        } else if (id_crc(f->id) != (uint16_t)((f->id[4] << 8) | f->id[5])) {
            f->status |= DISK_WD_CRC_ERROR;
            continue;
        } else {
            f->status &= (uint8_t)~DISK_WD_CRC_ERROR;
        }
        if (read) {
            found = disk_find_mark(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK),
                                   DATA_WITHIN, &mark);
            if (found < 0 || (mark & 0xFCu) != 0xF8u) {
                continue;                                      /* no data mark: search on */
            }
            g += (Byte)found;
            f->crc = disk_crc(DISK_CRC_AFTER_SYNC, mark);
            if (mark == DISK_MARK_DELETED || mark == 0xF9u) {
                f->status |= DISK_WD_RECORD_TYPE;
            }
        }
        f->g = g;
        f->found = true;
        f->next = time_of(f, g);
        return;
    }
    f->g = f->deadline;
    f->next = time_of(f, f->deadline);
}

static void start_search(DiskWd1793 *f, EmuTime t)
{
    Byte g = byte_from(f, t);
    f->deadline = index_after(g) + (SEARCH_REVS - 1u) * TRACK;
    search(f, g);
}

/* ---- Moving data ------------------------------------------------------------------ */

/* A byte for the CPU: LOST DATA if it had not taken the last. */
static void give(DiskWd1793 *f, uint8_t value)
{
    if (f->drq) {
        f->status |= DISK_WD_LOST_DATA;
    }
    f->data = value;
    f->drq = true;
}

/* The byte the CPU gave, or 00h and LOST DATA; DRQ asks for the next. */
static uint8_t take(DiskWd1793 *f, bool more)
{
    uint8_t value = f->data;
    if (f->drq) {
        f->status |= DISK_WD_LOST_DATA;
        value = 0x00;
    }
    f->drq = more;
    return value;
}

static void start_read(DiskWd1793 *f, unsigned length)
{
    f->count = 0;
    f->length = length;
    f->state = S_READ;
    f->next = time_of(f, f->g + 1u);
}

/* After a sector, read or written: the next one (m), or the end. */
static void sector_done(DiskWd1793 *f, EmuTime t)
{
    if (f->command & 0x10u) {
        f->sector++;
        f->deadline = index_after(f->g) + (SEARCH_REVS - 1u) * TRACK;
        search(f, f->g);
        return;
    }
    finish(f, t, 0);
}

/* The bytes a write sector puts after the gap: 12 00h, A1 A1 A1, the
 * mark, the data, the CRC, a 4Eh; slot `k` of them. */
static void write_slot(DiskWd1793 *f, unsigned k)
{
    unsigned data_first = 16u, data_end = data_first + f->length;
    uint8_t value;
    bool clockless = false;
    if (k < 12u) {
        value = 0x00;
    } else if (k < 15u) {
        value = 0xA1;
        clockless = true;
        if (k == 12u) {
            f->crc = 0xFFFFu;
        }
    } else if (k == 15u) {
        value = (f->command & 0x01u) ? DISK_MARK_DELETED : DISK_MARK_DATA;
    } else if (k < data_end) {
        value = take(f, k + 1u < data_end);
    } else if (k == data_end) {
        value = (uint8_t)(f->crc >> 8);
    } else if (k == data_end + 1u) {
        value = (uint8_t)f->crc;
    } else {
        value = 0x4E;
    }
    if (k < data_end) {
        f->crc = disk_crc(f->crc, value);
    }
    disk_put(f, f->g, value, clockless);
}

/* Write track's byte at `g`: F5 an A1 with a missing clock (the CRC
 * preset), F6 a C2, F7 the CRC (its second byte in the next slot). */
static void write_track_slot(DiskWd1793 *f)
{
    uint8_t value;
    bool clockless = false;
    if (f->crc_second) {
        f->crc_second = false;
        disk_put(f, f->g, (uint8_t)f->crc, false);
        return;
    }
    value = take(f, true);
    if (f->fm) {
        disk_put(f, f->g, 0x00, false);                        /* FM: unreadable as MFM */
        return;
    }
    if (value == 0xF5u) {
        value = 0xA1;
        clockless = true;
        f->crc = DISK_CRC_AFTER_SYNC;
    } else if (value == 0xF6u) {
        value = 0xC2;
        clockless = true;
    } else if (value == 0xF7u) {
        value = (uint8_t)(f->crc >> 8);
        f->crc_second = true;
    } else {
        f->crc = disk_crc(f->crc, value);
    }
    disk_put(f, f->g, value, clockless);
}

/* ---- Type I ---------------------------------------------------------------------- */

static uint32_t step_time(const DiskWd1793 *f)
{
    return STEP_MS[f->command & 3u] * f->clock.ms;
}

/* The stepping is over at `t`: verify, or the end. */
static void type1_done(DiskWd1793 *f, EmuTime t)
{
    if (f->command & 0x04u) {
        f->hld = true;
        f->state = S_SETTLE;
        f->next = t + SETTLE_MS * f->clock.ms;
        return;
    }
    finish(f, t, 0);
}

static void step_head(DiskWd1793 *f)
{
    DiskDrive *d = current(f);
    if (f->step_in) {
        d->cylinder = CORE_MIN(d->cylinder + 1u, DISK_MAX_CYLINDERS - 1u);
    } else if (d->cylinder > 0) {
        d->cylinder--;
    }
}

/* A step of Restore or Seek at `t`, or the end of one of Step's. */
static void type1_step(DiskWd1793 *f, EmuTime t)
{
    uint8_t kind = type1_kind(f->command);
    if (kind == CMD_RESTORE || kind == CMD_SEEK) {
        uint8_t target = kind == CMD_RESTORE ? 0u : f->data;
        if (kind == CMD_RESTORE && track0(f)) {
            f->track = 0;
        }
        if (f->track == target && (kind == CMD_SEEK || track0(f))) {
            type1_done(f, t);
            return;
        }
        if (f->count == 0) {
            finish(f, t, DISK_WD_NOT_FOUND);                 /* 255 steps: no track 0 */
            return;
        }
        f->count--;
        f->step_in = kind == CMD_SEEK && target > f->track;
        f->track = (uint8_t)(f->step_in ? f->track + 1u : f->track - 1u);
        step_head(f);
        f->next = t + step_time(f);
        return;
    }
    if (f->count == 0) {
        type1_done(f, t);                                  /* the step's time is over */
        return;
    }
    f->count = 0;
    if (kind != CMD_STEP) {
        f->step_in = kind == CMD_STEP_IN;
    }
    if (f->command & 0x10u) {
        f->track = (uint8_t)(f->step_in ? f->track + 1u : f->track - 1u);
    }
    step_head(f);
    f->next = t + step_time(f);
}

/* ---- The state machine ---------------------------------------------------------- */

static void advance(DiskWd1793 *f)
{
    EmuTime t = f->next;
    uint8_t kind = f->command & 0xF0u;
    switch (f->state) {
    case S_STEP:
        type1_step(f, t);
        break;
    case S_SETTLE:
        f->state = S_SEARCH;
        start_search(f, t);
        break;
    case S_DELAY:
        if ((kind == CMD_WRITE || kind == CMD_WRITE + 0x10u || kind == CMD_WRITE_TRACK) &&
            protected_disk(f)) {
            finish(f, t, DISK_WD_PROTECTED);
        } else if (kind == CMD_READ_TRACK || kind == CMD_WRITE_TRACK) {
            if (kind == CMD_WRITE_TRACK) {
                f->drq = true;                                 /* the first byte, now */
            }
            f->g = index_from(byte_from(f, t));
            f->state = S_TRACK_INDEX;
            f->next = has_disk(f) ? time_of(f, f->g) : NEVER;
        } else {
            start_search(f, t);
        }
        break;
    case S_SEARCH:
        if (!f->found) {
            finish(f, t, DISK_WD_NOT_FOUND);                     /* RNF; SEEK ERROR */
        } else if (f->type1) {
            finish(f, t, 0);                                   /* verified */
        } else if (kind == CMD_READ_ADDRESS) {
            start_read(f, 6);
        } else if ((kind & 0xE0u) == CMD_READ) {
            start_read(f, 128u << (f->id[3] & 3u));
        } else {
            f->state = S_WRITE_DRQ;
            f->next = time_of(f, f->g + WRITE_DRQ_AT);
        }
        break;
    case S_READ: {
        uint8_t value = disk_byte(f, f->g);
        give(f, value);
        f->crc = disk_crc(f->crc, value);
        f->g++;
        f->count++;
        if (f->count < f->length) {
            f->next = time_of(f, f->g + 1u);
        } else if (kind == CMD_READ_TRACK) {
            finish(f, t, 0);
        } else if (kind == CMD_READ_ADDRESS) {
            f->sector = f->id[0];
            finish(f, t, id_crc(f->id) != (uint16_t)((f->id[4] << 8) | f->id[5])
                             ? DISK_WD_CRC_ERROR : 0);
        } else {
            f->state = S_READ_CRC;
            f->next = time_of(f, f->g + 2u);
        }
        break;
    }
    case S_READ_CRC: {
        uint16_t stored = (uint16_t)((disk_byte(f, f->g) << 8) | disk_byte(f, f->g + 1u));
        f->g += 2;
        if (stored != f->crc) {
            finish(f, t, DISK_WD_CRC_ERROR);
        } else {
            sector_done(f, t);
        }
        break;
    }
    case S_WRITE_DRQ:
        f->drq = true;
        f->state = S_WRITE_START;
        f->next = time_of(f, f->g + WRITE_GAP);
        break;
    case S_WRITE_START:
        if (f->drq) {
            f->drq = false;
            finish(f, t, DISK_WD_LOST_DATA);                     /* no data in time */
            break;
        }
        f->g += WRITE_GAP;
        f->length = 128u << (f->id[3] & 3u);
        f->count = 0;
        f->state = S_WRITE;
        f->next = t;
        /* fall through */
    case S_WRITE:
        if (kind == CMD_WRITE_TRACK) {
            write_track_slot(f);
            f->g++;
            if (++f->count >= TRACK) {
                f->drq = false;
                finish(f, time_of(f, f->g), 0);
                break;
            }
        } else {
            write_slot(f, f->count);
            f->g++;
            if (++f->count >= 16u + f->length + 3u) {
                sector_done(f, time_of(f, f->g));
                break;
            }
        }
        f->next = time_of(f, f->g);
        break;
    case S_TRACK_INDEX:
        if (kind == CMD_READ_TRACK) {
            start_read(f, TRACK);
        } else if (f->drq) {
            f->drq = false;
            finish(f, t, DISK_WD_LOST_DATA);
        } else {
            f->count = 0;
            f->crc_second = false;
            f->state = S_WRITE;
            f->next = t;
        }
        break;
    default:
        f->busy = false;
        break;
    }
}

void disk_wd_sync(DiskWd1793 *f, EmuTime now)
{
    while (f->busy && f->next <= now) {
        advance(f);
    }
}

/* ---- Commands --------------------------------------------------------------------- */

static void start_type1(DiskWd1793 *f, EmuTime now)
{
    uint8_t kind = type1_kind(f->command);
    f->type1 = true;
    f->status = 0;
    f->busy = true;
    f->hld = (f->command & 0x08u) != 0;
    f->count = kind == CMD_RESTORE || kind == CMD_SEEK ? 255u : 1u;
    f->state = S_STEP;
    f->next = now;
    disk_wd_sync(f, now);
}

/* READY: the input the machine drives, or (the Beta's) the head loaded. */
static bool ready(DiskWd1793 *f, EmuTime now)
{
    return f->ready_wired ? f->ready : disk_wd_head_loaded(f, now);
}

static void start_type23(DiskWd1793 *f, EmuTime now)
{
    f->type1 = false;
    f->status = 0;
    f->drq = false;
    if (!ready(f, now)) {
        f->intrq = true;                                       /* not ready */
        return;
    }
    f->hld = true;
    f->busy = true;
    f->state = S_DELAY;
    f->next = (f->command & 0x04u) ? now + SETTLE_MS * f->clock.ms : now;
    disk_wd_sync(f, now);
}

static void force_interrupt(DiskWd1793 *f, EmuTime now)
{
    if (f->busy) {
        f->busy = false;
        f->state = S_IDLE;
        f->idle_since = now;
    } else {
        f->type1 = true;
        f->status = 0;
    }
    f->drq = false;
    f->index_irq = (f->command & 0x04u) != 0;
    f->index_irq_from = now;
    f->intrq = (f->command & 0x08u) != 0;
}

void disk_wd_write_command(DiskWd1793 *f, uint8_t value, EmuTime now)
{
    disk_wd_sync(f, now);
    if (f->reset) {
        return;
    }
    if ((value & 0xF0u) == CMD_FORCE) {
        f->command = value;
        force_interrupt(f, now);
        return;
    }
    if (f->busy) {
        return;                                                /* ignored while busy */
    }
    f->command = value;
    f->intrq = false;
    f->index_irq = false;
    if (!(value & 0x80u)) {
        start_type1(f, now);
    } else {
        start_type23(f, now);
    }
}

uint8_t disk_wd_read_status(DiskWd1793 *f, EmuTime now)
{
    uint8_t s;
    disk_wd_sync(f, now);
    s = f->status;
    f->intrq = false;
    f->index_irq_from = now;
    if (!ready(f, now)) {
        s |= DISK_WD_NOT_READY;
    }
    if (f->type1) {
        s &= (uint8_t)(DISK_WD_NOT_FOUND | DISK_WD_CRC_ERROR | DISK_WD_NOT_READY);
        s |= f->hld && f->hlt ? DISK_WD_HEAD_LOADED : 0u;
        s |= protected_disk(f) ? DISK_WD_PROTECTED : 0u;
        s |= track0(f) ? DISK_WD_LOST_DATA : 0u;                   /* TRACK 0 */
        s |= index_pulse(f, now) ? DISK_WD_DRQ : 0u;              /* INDEX */
    } else {
        s |= f->drq ? DISK_WD_DRQ : 0u;
    }
    return (uint8_t)(s | (f->busy ? DISK_WD_BUSY : 0u));
}

void disk_wd_write_track(DiskWd1793 *f, uint8_t value, EmuTime now)
{
    disk_wd_sync(f, now);
    f->track = value;
}

uint8_t disk_wd_read_track(DiskWd1793 *f, EmuTime now)
{
    disk_wd_sync(f, now);
    return f->track;
}

void disk_wd_write_sector(DiskWd1793 *f, uint8_t value, EmuTime now)
{
    disk_wd_sync(f, now);
    f->sector = value;
}

uint8_t disk_wd_read_sector(DiskWd1793 *f, EmuTime now)
{
    disk_wd_sync(f, now);
    return f->sector;
}

void disk_wd_write_data(DiskWd1793 *f, uint8_t value, EmuTime now)
{
    disk_wd_sync(f, now);
    f->data = value;
    f->drq = false;
}

uint8_t disk_wd_read_data(DiskWd1793 *f, EmuTime now)
{
    disk_wd_sync(f, now);
    f->drq = false;
    return f->data;
}

bool disk_wd_intrq(DiskWd1793 *f, EmuTime now)
{
    disk_wd_sync(f, now);
    if (f->index_irq && has_disk(f) &&
        now >= time_of(f, index_after(byte_from(f, f->index_irq_from)))) {
        f->intrq = true;                                       /* an index pulse came */
    }
    return f->intrq;
}

bool disk_wd_drq(DiskWd1793 *f, EmuTime now)
{
    disk_wd_sync(f, now);
    return f->drq;
}

void disk_wd_select(DiskWd1793 *f, unsigned drive, unsigned side, EmuTime now)
{
    disk_wd_sync(f, now);
    if (drive == f->drive && side == f->side) {
        return;
    }
    f->drive = drive % DISK_WD_DRIVES;
    f->side = side & 1u;
    if (f->busy && f->state == S_SEARCH) {
        search(f, byte_from(f, now));                          /* under the other head */
    }
}

/* ---- Set up ---------------------------------------------------------------------- */

void disk_wd_init(DiskWd1793 *f, uint32_t cpu_hz)
{
    memset(f, 0, sizeof *f);
    disk_clock_init(&f->clock, cpu_hz);
    f->wired = (1u << DISK_WD_DRIVES) - 1u;
    disk_wd_power_on(f);
}

void disk_wd_fini(DiskWd1793 *f)
{
    unsigned i;
    for (i = 0; i < DISK_WD_DRIVES; i++) {
        disk_free(&f->drives[i].disk);
    }
}

void disk_wd_power_on(DiskWd1793 *f)
{
    unsigned i;
    f->command = f->track = f->sector = f->data = f->status = 0;
    f->busy = f->drq = f->intrq = f->hld = f->index_irq = f->reset = false;
    f->type1 = true;
    f->state = S_IDLE;
    for (i = 0; i < DISK_WD_DRIVES; i++) {
        f->drives[i].cylinder = 0;
    }
}

void disk_wd_master_reset(DiskWd1793 *f, bool held, EmuTime now)
{
    disk_wd_sync(f, now);
    if (held == f->reset) {
        return;
    }
    f->reset = held;
    if (held) {
        f->busy = f->drq = f->intrq = f->index_irq = false;
        f->state = S_IDLE;
        f->command = 0x03;
        f->type1 = true;
        f->status = 0;
        return;
    }
    f->sector = 0x01;
    f->command = 0x03;                                         /* Restore, 30 ms steps */
    start_type1(f, now);
}

void disk_wd_insert(DiskWd1793 *f, unsigned drive, Disk *disk)
{
    DiskDrive *d = &f->drives[drive % DISK_WD_DRIVES];
    disk_free(&d->disk);
    d->disk = *disk;
    memset(disk, 0, sizeof *disk);
}

void disk_wd_eject(DiskWd1793 *f, unsigned drive)
{
    disk_free(&f->drives[drive % DISK_WD_DRIVES].disk);
}
