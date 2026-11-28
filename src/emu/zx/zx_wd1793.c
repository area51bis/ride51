/*
 * emu/zx/zx_wd1793.c - The WD1793 and its drives (see zx_wd1793.h).
 *
 * Time on the disk is counted in bytes: byte g (since the machine
 * started) passes the head from T-state time_of(g); index pulses come at
 * multiples of ZX_DISK_TRACK_BYTES, lasting 10 ms. A command's progress
 * is a state and the time its next step falls due (`next`); zx_wd_sync
 * runs the steps that are due.
 */
#include "emu/zx/zx_wd1793.h"

#include "core/alloc.h"

#include <string.h>

#define TRACK         ZX_DISK_TRACK_BYTES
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

typedef uint64_t Byte;   /* a byte's number since time 0 */

static EmuTime time_of(const ZxWd1793 *f, Byte g)
{
    return (g * f->rev + TRACK - 1u) / TRACK;
}

/* The first byte that starts at `t` or later. */
static Byte byte_from(const ZxWd1793 *f, EmuTime t)
{
    return (t * TRACK + f->rev - 1u) / f->rev;
}

/* The first index (a byte number) after byte `g`, and at `g` or after. */
static Byte index_after(Byte g)
{
    return (g / TRACK + 1u) * TRACK;
}

static Byte index_from(Byte g)
{
    return (g + TRACK - 1u) / TRACK * TRACK;
}

/* Type I's commands by their high bits: Restore 00h and Seek 10h, then
 * Step, Step in, Step out by 20h. */
static uint8_t type1_kind(uint8_t command)
{
    return (command & 0xE0u) == 0 ? (uint8_t)(command & 0xF0u) : (uint8_t)(command & 0xE0u);
}

static ZxDrive *current(ZxWd1793 *f)
{
    return &f->drives[f->drive];
}

static bool has_disk(ZxWd1793 *f)
{
    return zx_disk_present(&current(f)->disk);
}

static uint8_t disk_byte(ZxWd1793 *f, Byte g)
{
    const uint8_t *track = zx_disk_track(&current(f)->disk, current(f)->cylinder, f->side);
    return track != NULL ? track[g % TRACK] : 0x4Eu;
}

static void disk_put(ZxWd1793 *f, Byte g, uint8_t value, bool clockless)
{
    ZxDrive *d = current(f);
    if (zx_disk_track(&d->disk, d->cylinder, f->side) != NULL) {
        zx_disk_write(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK), value, clockless);
    }
}

static bool index_pulse(ZxWd1793 *f, EmuTime t)
{
    return has_disk(f) && t % f->rev < f->rev / 20u;          /* 10 ms of 200 */
}

static bool protected_disk(ZxWd1793 *f)
{
    return !has_disk(f) || current(f)->disk.write_protected;
}

/* ---- Commands' ends ------------------------------------------------------------------ */

static void finish(ZxWd1793 *f, EmuTime t, uint8_t bits)
{
    f->status |= bits;
    f->busy = false;
    f->intrq = true;
    f->state = S_IDLE;
    f->idle_since = t;
}

bool zx_wd_head_loaded(ZxWd1793 *f, EmuTime now)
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
static bool id_wanted(const ZxWd1793 *f)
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
    uint16_t crc = zx_disk_crc(ZX_DISK_CRC_AFTER_SYNC, ZX_DISK_MARK_ID);
    unsigned i;
    for (i = 0; i < 4; i++) {
        crc = zx_disk_crc(crc, id[i]);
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
static void search(ZxWd1793 *f, Byte from)
{
    ZxDrive *d = current(f);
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
        long found = zx_disk_find_mark(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK),
                                       (unsigned)within, &mark);
        Byte id;
        unsigned i;
        if (found < 0) {
            g += within;
            continue;
        }
        g += (Byte)found;
        if (mark != ZX_DISK_MARK_ID) {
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
            f->status |= ZX_WD_CRC_ERROR;
            continue;
        } else {
            f->status &= (uint8_t)~ZX_WD_CRC_ERROR;
        }
        if (read) {
            found = zx_disk_find_mark(&d->disk, d->cylinder, f->side, (unsigned)(g % TRACK),
                                      DATA_WITHIN, &mark);
            if (found < 0 || (mark & 0xFCu) != 0xF8u) {
                continue;                                      /* no data mark: search on */
            }
            g += (Byte)found;
            f->crc = zx_disk_crc(ZX_DISK_CRC_AFTER_SYNC, mark);
            if (mark == ZX_DISK_MARK_DELETED || mark == 0xF9u) {
                f->status |= ZX_WD_RECORD_TYPE;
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

static void start_search(ZxWd1793 *f, EmuTime t)
{
    Byte g = byte_from(f, t);
    f->deadline = index_after(g) + (SEARCH_REVS - 1u) * TRACK;
    search(f, g);
}

/* ---- Moving data ------------------------------------------------------------------ */

/* A byte for the CPU: LOST DATA if it had not taken the last. */
static void give(ZxWd1793 *f, uint8_t value)
{
    if (f->drq) {
        f->status |= ZX_WD_LOST_DATA;
    }
    f->data = value;
    f->drq = true;
}

/* The byte the CPU gave, or 00h and LOST DATA; DRQ asks for the next. */
static uint8_t take(ZxWd1793 *f, bool more)
{
    uint8_t value = f->data;
    if (f->drq) {
        f->status |= ZX_WD_LOST_DATA;
        value = 0x00;
    }
    f->drq = more;
    return value;
}

static void start_read(ZxWd1793 *f, unsigned length)
{
    f->count = 0;
    f->length = length;
    f->state = S_READ;
    f->next = time_of(f, f->g + 1u);
}

/* After a sector, read or written: the next one (m), or the end. */
static void sector_done(ZxWd1793 *f, EmuTime t)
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
static void write_slot(ZxWd1793 *f, unsigned k)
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
        value = (f->command & 0x01u) ? ZX_DISK_MARK_DELETED : ZX_DISK_MARK_DATA;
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
        f->crc = zx_disk_crc(f->crc, value);
    }
    disk_put(f, f->g, value, clockless);
}

/* Write track's byte at `g`: F5 an A1 with a missing clock (the CRC
 * preset), F6 a C2, F7 the CRC (its second byte in the next slot). */
static void write_track_slot(ZxWd1793 *f)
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
        f->crc = ZX_DISK_CRC_AFTER_SYNC;
    } else if (value == 0xF6u) {
        value = 0xC2;
        clockless = true;
    } else if (value == 0xF7u) {
        value = (uint8_t)(f->crc >> 8);
        f->crc_second = true;
    } else {
        f->crc = zx_disk_crc(f->crc, value);
    }
    disk_put(f, f->g, value, clockless);
}

/* ---- Type I ---------------------------------------------------------------------- */

static uint32_t step_time(const ZxWd1793 *f)
{
    return STEP_MS[f->command & 3u] * f->ms;
}

/* The stepping is over at `t`: verify, or the end. */
static void type1_done(ZxWd1793 *f, EmuTime t)
{
    if (f->command & 0x04u) {
        f->hld = true;
        f->state = S_SETTLE;
        f->next = t + SETTLE_MS * f->ms;
        return;
    }
    finish(f, t, 0);
}

static void step_head(ZxWd1793 *f)
{
    ZxDrive *d = current(f);
    if (f->step_in) {
        d->cylinder = CORE_MIN(d->cylinder + 1u, ZX_DISK_MAX_CYLINDERS - 1u);
    } else if (d->cylinder > 0) {
        d->cylinder--;
    }
}

/* A step of Restore or Seek at `t`, or the end of one of Step's. */
static void type1_step(ZxWd1793 *f, EmuTime t)
{
    uint8_t kind = type1_kind(f->command);
    if (kind == CMD_RESTORE || kind == CMD_SEEK) {
        uint8_t target = kind == CMD_RESTORE ? 0u : f->data;
        if (kind == CMD_RESTORE && current(f)->cylinder == 0) {
            f->track = 0;
        }
        if (f->track == target && (kind == CMD_SEEK || current(f)->cylinder == 0)) {
            type1_done(f, t);
            return;
        }
        if (f->count == 0) {
            finish(f, t, ZX_WD_NOT_FOUND);                 /* 255 steps: no track 0 */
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

static void advance(ZxWd1793 *f)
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
            finish(f, t, ZX_WD_PROTECTED);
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
            finish(f, t, ZX_WD_NOT_FOUND);                     /* RNF; SEEK ERROR */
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
        f->crc = zx_disk_crc(f->crc, value);
        f->g++;
        f->count++;
        if (f->count < f->length) {
            f->next = time_of(f, f->g + 1u);
        } else if (kind == CMD_READ_TRACK) {
            finish(f, t, 0);
        } else if (kind == CMD_READ_ADDRESS) {
            f->sector = f->id[0];
            finish(f, t, id_crc(f->id) != (uint16_t)((f->id[4] << 8) | f->id[5])
                             ? ZX_WD_CRC_ERROR : 0);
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
            finish(f, t, ZX_WD_CRC_ERROR);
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
            finish(f, t, ZX_WD_LOST_DATA);                     /* no data in time */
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
            finish(f, t, ZX_WD_LOST_DATA);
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

void zx_wd_sync(ZxWd1793 *f, EmuTime now)
{
    while (f->busy && f->next <= now) {
        advance(f);
    }
}

/* ---- Commands --------------------------------------------------------------------- */

static void start_type1(ZxWd1793 *f, EmuTime now)
{
    uint8_t kind = type1_kind(f->command);
    f->type1 = true;
    f->status = 0;
    f->busy = true;
    f->hld = (f->command & 0x08u) != 0;
    f->count = kind == CMD_RESTORE || kind == CMD_SEEK ? 255u : 1u;
    f->state = S_STEP;
    f->next = now;
    zx_wd_sync(f, now);
}

static void start_type23(ZxWd1793 *f, EmuTime now)
{
    f->type1 = false;
    f->status = 0;
    f->drq = false;
    if (!zx_wd_head_loaded(f, now)) {
        f->intrq = true;                                       /* not ready */
        return;
    }
    f->busy = true;
    f->state = S_DELAY;
    f->next = (f->command & 0x04u) ? now + SETTLE_MS * f->ms : now;
    zx_wd_sync(f, now);
}

static void force_interrupt(ZxWd1793 *f, EmuTime now)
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

void zx_wd_write_command(ZxWd1793 *f, uint8_t value, EmuTime now)
{
    zx_wd_sync(f, now);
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

uint8_t zx_wd_read_status(ZxWd1793 *f, EmuTime now)
{
    uint8_t s;
    zx_wd_sync(f, now);
    s = f->status;
    f->intrq = false;
    f->index_irq_from = now;
    if (!zx_wd_head_loaded(f, now)) {
        s |= ZX_WD_NOT_READY;                                  /* the Beta's READY is HLD */
    }
    if (f->type1) {
        s &= (uint8_t)(ZX_WD_NOT_FOUND | ZX_WD_CRC_ERROR | ZX_WD_NOT_READY);
        s |= f->hld && f->hlt ? ZX_WD_HEAD_LOADED : 0u;
        s |= protected_disk(f) ? ZX_WD_PROTECTED : 0u;
        s |= current(f)->cylinder == 0 ? ZX_WD_LOST_DATA : 0u;   /* TRACK 0 */
        s |= index_pulse(f, now) ? ZX_WD_DRQ : 0u;              /* INDEX */
    } else {
        s |= f->drq ? ZX_WD_DRQ : 0u;
    }
    return (uint8_t)(s | (f->busy ? ZX_WD_BUSY : 0u));
}

void zx_wd_write_track(ZxWd1793 *f, uint8_t value, EmuTime now)
{
    zx_wd_sync(f, now);
    f->track = value;
}

uint8_t zx_wd_read_track(ZxWd1793 *f, EmuTime now)
{
    zx_wd_sync(f, now);
    return f->track;
}

void zx_wd_write_sector(ZxWd1793 *f, uint8_t value, EmuTime now)
{
    zx_wd_sync(f, now);
    f->sector = value;
}

uint8_t zx_wd_read_sector(ZxWd1793 *f, EmuTime now)
{
    zx_wd_sync(f, now);
    return f->sector;
}

void zx_wd_write_data(ZxWd1793 *f, uint8_t value, EmuTime now)
{
    zx_wd_sync(f, now);
    f->data = value;
    f->drq = false;
}

uint8_t zx_wd_read_data(ZxWd1793 *f, EmuTime now)
{
    zx_wd_sync(f, now);
    f->drq = false;
    return f->data;
}

bool zx_wd_intrq(ZxWd1793 *f, EmuTime now)
{
    zx_wd_sync(f, now);
    if (f->index_irq && has_disk(f) &&
        now >= time_of(f, index_after(byte_from(f, f->index_irq_from)))) {
        f->intrq = true;                                       /* an index pulse came */
    }
    return f->intrq;
}

bool zx_wd_drq(ZxWd1793 *f, EmuTime now)
{
    zx_wd_sync(f, now);
    return f->drq;
}

void zx_wd_select(ZxWd1793 *f, unsigned drive, unsigned side, EmuTime now)
{
    zx_wd_sync(f, now);
    if (drive == f->drive && side == f->side) {
        return;
    }
    f->drive = drive % ZX_WD_DRIVES;
    f->side = side & 1u;
    if (f->busy && f->state == S_SEARCH) {
        search(f, byte_from(f, now));                          /* under the other head */
    }
}

/* ---- Set up ---------------------------------------------------------------------- */

void zx_wd_init(ZxWd1793 *f, uint32_t cpu_hz)
{
    memset(f, 0, sizeof *f);
    f->rev = cpu_hz / 5u;                                      /* 300 rpm */
    f->ms = cpu_hz / 1000u;
    zx_wd_power_on(f);
}

void zx_wd_fini(ZxWd1793 *f)
{
    unsigned i;
    for (i = 0; i < ZX_WD_DRIVES; i++) {
        zx_disk_free(&f->drives[i].disk);
    }
}

void zx_wd_power_on(ZxWd1793 *f)
{
    unsigned i;
    f->command = f->track = f->sector = f->data = f->status = 0;
    f->busy = f->drq = f->intrq = f->hld = f->index_irq = f->reset = false;
    f->type1 = true;
    f->state = S_IDLE;
    for (i = 0; i < ZX_WD_DRIVES; i++) {
        f->drives[i].cylinder = 0;
    }
}

void zx_wd_master_reset(ZxWd1793 *f, bool held, EmuTime now)
{
    zx_wd_sync(f, now);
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

void zx_wd_insert(ZxWd1793 *f, unsigned drive, ZxDisk *disk)
{
    ZxDrive *d = &f->drives[drive % ZX_WD_DRIVES];
    zx_disk_free(&d->disk);
    d->disk = *disk;
    memset(disk, 0, sizeof *disk);
}

void zx_wd_eject(ZxWd1793 *f, unsigned drive)
{
    zx_disk_free(&f->drives[drive % ZX_WD_DRIVES].disk);
}
