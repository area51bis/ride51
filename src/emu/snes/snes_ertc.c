/*
 * emu/snes/snes_ertc.c - Epson's RTC-4513 (see snes_ertc.h).
 *
 * Its clocks are counted lazily, second by second: what the chip does in a second's first
 * clocks (the rounding in its first 256, the periodic flag's duty in its first 1/128, the
 * 1/64 flag) applied once for the clocks of each second that passed.
 */
#include "emu/snes/snes_ertc.h"

#include "core/date.h"

#include <string.h>

#define NEVER  EMU_TIME_NEVER
#define SECOND SNES_ERTC_HZ     /* its clocks a second */
#define WAIT   8u               /* its clocks until ready after an access */
#define DAY    86400u

enum { MODE, SEEK, READ, WRITE };

/* ---- Counting (the chip's carries of bad digits, as ares) ------------------------------ */

static uint8_t bump(uint8_t digit)   /* a low digit's next: 0-8 and 12 count, else 0 */
{
    return (uint8_t)((digit + 1u) & 15u);
}

static void next_year(SnesErtc *r)
{
    if (r->yearlo <= 8u || r->yearlo == 12u) {
        r->yearlo = bump(r->yearlo);
    } else {
        r->yearlo = !(r->yearlo & 1u);
        r->yearhi = r->yearhi <= 8u || r->yearhi == 12u ? bump(r->yearhi) : !(r->yearhi & 1u);
    }
}

static void next_month(SnesErtc *r)
{
    if (r->monthhi == 0 || !(r->monthlo & 2u)) {
        if (r->monthlo <= 8u || r->monthlo == 12u) {
            r->monthlo = bump(r->monthlo);
        } else {
            r->monthlo = !(r->monthlo & 1u);
            r->monthhi ^= 1u;
        }
    } else {
        r->monthlo = !(r->monthlo & 1u);
        r->monthhi = 0;
        next_year(r);
    }
}

static void first_of_month(SnesErtc *r)
{
    r->daylo = 1;
    r->dayhi = 0;
    next_month(r);
}

/* Whether today is the last of a month of `days` (the chip's own tests of its digits). */
static bool month_ends(const SnesErtc *r, unsigned days)
{
    unsigned hi = r->dayhi, lo = r->daylo;
    switch (days) {
    case 28: return hi == 3u || (hi == 2u && lo >= 8u);
    case 29: return hi == 3u || (hi == 2u && lo > 8u && lo != 12u);
    case 30: return hi == 3u || (hi == 2u && (lo == 10u || lo == 14u));
    default: return hi == 3u && (lo & 3u);
    }
}

static void next_day(SnesErtc *r)
{
    /* January-December as 01h-09h, 10h-12h */
    static const uint8_t DAYS[32] = { 30, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31, 30,
                                      31, 30, 31, 30, 31, 30, 31, 30, 31, 30, 31, 30, 31, 30,
                                      31, 30, 31, 30 };
    unsigned days;
    if (r->calendar == 0) {
        return;
    }
    r->weekday = (uint8_t)((r->weekday + 1u + (r->weekday == 6u)) & 7u);
    days = DAYS[r->monthhi << 4 | r->monthlo];
    if (days == 28u && (((r->yearhi & 1u) == 0 && (r->yearlo & 3u) == 0) ||
                        ((r->yearhi & 1u) == 1u && ((r->yearlo - 2u) & 3u) == 0))) {
        days++;
    }
    if (month_ends(r, days)) {
        first_of_month(r);
    } else if (r->daylo <= 8u || r->daylo == 12u) {
        r->daylo = bump(r->daylo);
    } else {
        r->daylo = !(r->daylo & 1u);
        r->dayhi = (uint8_t)((r->dayhi + 1u) & 3u);
    }
}

static void next_hour(SnesErtc *r)
{
    if (r->atime) {
        if (r->hourhi < 2u || (r->hourlo != 3u && !(r->hourlo & 4u))) {
            if (r->hourlo <= 8u || (r->hourhi >= 2u && r->hourlo >= 12u) || r->hourlo == 12u) {
                r->hourlo = bump(r->hourlo);
            } else {
                r->hourlo = !(r->hourlo & 1u);
                r->hourhi = (uint8_t)((r->hourhi + 1u) & 3u);
            }
        } else {
            r->hourlo = !(r->hourlo & 1u);
            r->hourhi = 0;
            next_day(r);
        }
    } else if (r->hourhi == 0) {
        if (r->hourlo <= 8u || r->hourlo == 12u) {
            r->hourlo = bump(r->hourlo);
        } else {
            r->hourlo = !(r->hourlo & 1u);
            r->hourhi ^= 1u;
        }
    } else {
        if (r->hourlo & 1u) {
            r->meridian ^= 1u;
        }
        if (r->hourlo < 2u || r->hourlo == 4u || r->hourlo == 5u || r->hourlo == 8u ||
            r->hourlo == 12u) {
            r->hourlo = bump(r->hourlo);
        } else {
            r->hourlo = !(r->hourlo & 1u);
            r->hourhi ^= 1u;
        }
        if (r->meridian == 0 && !(r->hourlo & 1u)) {
            next_day(r);
        }
    }
}

static void next_minute(SnesErtc *r)
{
    if (r->minutelo <= 8u || r->minutelo == 12u) {
        r->minutelo = bump(r->minutelo);
    } else {
        r->minutelo = 0;
        if (r->minutehi < 5u) {
            r->minutehi++;
        } else {
            r->minutehi = 0;
            next_hour(r);
        }
    }
}

static void next_second(SnesErtc *r)
{
    if (r->secondlo <= 8u || r->secondlo == 12u) {
        r->secondlo = bump(r->secondlo);
    } else {
        r->secondlo = 0;
        if (r->secondhi < 5u) {
            r->secondhi++;
        } else {
            r->secondhi = 0;
            next_minute(r);
        }
    }
}

/* ---- A second's events ------------------------------------------------------------------- */

static void flag(SnesErtc *r, unsigned period)
{
    if (!r->stop && !r->pause && period == r->irqperiod) {
        r->irqflag = 1;
    }
}

static void round_seconds(SnesErtc *r)
{
    if (r->roundseconds) {
        r->roundseconds = 0;
        if (r->secondhi >= 3u) {
            next_minute(r);
        }
        r->secondlo = r->secondhi = 0;
    }
}

/* The early clocks of a second, from position `from` to `to` (inclusive) of its clocks. */
static void early_clocks(SnesErtc *r, uint32_t from, uint32_t to)
{
    if (from < 0x100u) {
        round_seconds(r);
    }
    if (from < 0x4000u && r->irqduty) {
        r->irqflag = 0;
    }
    if (from < 0x8000u) {
        flag(r, 0);
    }
    if (from == 0) {   /* the second itself */
        r->seconds++;
        flag(r, 1);
        if (r->seconds % 60u == 0) {
            flag(r, 2);
        }
        if (r->seconds % 1440u == 0) {
            flag(r, 3);
            r->seconds = 0;
        }
        if (!r->stop && !r->pause) {
            if (r->hold) {
                r->holdtick = true;
            } else {
                r->resync = 1;
                next_second(r);
            }
        }
        if (to > 0) {
            early_clocks(r, 1, to);
        }
    }
}

static void run(SnesErtc *r, EmuTime now)
{
    uint64_t target = now > r->origin ? emu_clock_ticks(&r->clock, now - r->origin) : 0;
    while (r->done < target) {
        uint64_t from = r->done + 1u, end = (from / SECOND + 1u) * SECOND - 1u;
        uint64_t to = CORE_MIN(target, end);
        early_clocks(r, (uint32_t)(from % SECOND), (uint32_t)(to % SECOND));
        r->done = to;
    }
    if (r->ready_at <= now) {
        r->ready = true;
        r->ready_at = NEVER;
    }
}

/* Busy for its 8 clocks after an access. */
static void busy(SnesErtc *r)
{
    r->ready = false;
    r->ready_at = r->origin + emu_clock_time(&r->clock, r->done + WAIT);
}

/* ---- The registers ----------------------------------------------------------------------- */

static unsigned read_register(SnesErtc *r, unsigned address)
{
    unsigned flagged;
    switch (address & 15u) {
    case 0: return r->secondlo;
    case 1: return r->secondhi | r->battery << 3;
    case 2: return r->minutelo;
    case 3: return r->minutehi | r->resync << 3;
    case 4: return r->hourlo;
    case 5: return r->hourhi | r->meridian << 2 | r->resync << 3;
    case 6: return r->daylo;
    case 7: return r->dayhi | r->dayram << 2 | r->resync << 3;
    case 8: return r->monthlo;
    case 9: return r->monthhi | r->monthram << 1 | r->resync << 3;
    case 10: return r->yearlo;
    case 11: return r->yearhi;
    case 12: return r->weekday | r->resync << 3;
    case 13:
        flagged = r->irqflag & !r->irqmask;
        r->irqflag = 0;
        return r->hold | r->calendar << 1 | flagged << 2 | r->roundseconds << 3;
    case 14: return r->irqmask | r->irqduty << 1 | r->irqperiod << 2;
    default: return r->pause | r->stop << 1 | r->atime << 2 | r->test << 3;
    }
}

/* 12 or 24 hours: the meridian only with 12, the tens of hours' second bit only with 24. */
static void hour_mode(SnesErtc *r)
{
    if (r->atime) {
        r->meridian = 0;
    } else {
        r->hourhi &= 1u;
    }
}

static void write_register(SnesErtc *r, unsigned address, unsigned v)
{
    switch (address & 15u) {
    case 0: r->secondlo = (uint8_t)v; break;
    case 1: r->secondhi = v & 7u; r->battery = (uint8_t)(v >> 3 & 1u); break;
    case 2: r->minutelo = (uint8_t)v; break;
    case 3: r->minutehi = v & 7u; break;
    case 4: r->hourlo = (uint8_t)v; break;
    case 5:
        r->hourhi = v & 3u;
        r->meridian = v >> 2 & 1u;
        hour_mode(r);
        break;
    case 6: r->daylo = (uint8_t)v; break;
    case 7: r->dayhi = v & 3u; r->dayram = v >> 2 & 1u; break;
    case 8: r->monthlo = (uint8_t)v; break;
    case 9: r->monthhi = v & 1u; r->monthram = v >> 1 & 3u; break;
    case 10: r->yearlo = (uint8_t)v; break;
    case 11: r->yearhi = (uint8_t)v; break;
    case 12: r->weekday = v & 7u; break;
    case 13: {
        bool held = r->hold != 0;
        r->hold = v & 1u;
        r->calendar = v >> 1 & 1u;
        r->roundseconds = v >> 3 & 1u;
        if (held && !r->hold && r->holdtick) {   /* a second passed while held */
            r->holdtick = false;
            next_second(r);
        }
        break;
    }
    case 14: r->irqmask = v & 1u; r->irqduty = v >> 1 & 1u; r->irqperiod = v >> 2 & 3u; break;
    default:
        r->pause = v & 1u;
        r->stop = v >> 1 & 1u;
        r->atime = v >> 2 & 1u;
        r->test = v >> 3 & 1u;
        hour_mode(r);
        if (r->pause) {
            r->secondlo = r->secondhi = 0;
        }
        break;
    }
}

/* ---- The chip ------------------------------------------------------------------------- */

void snes_ertc_init(SnesErtc *r, uint64_t master_hz)
{
    memset(r, 0, sizeof *r);
    emu_clock_init(&r->clock, SNES_ERTC_HZ, 1, master_hz);
    r->ready_at = NEVER;
    snes_ertc_set(r, 0);
}

void snes_ertc_set(SnesErtc *r, int64_t local)
{
    CoreDate d;
    unsigned second;
    core_date_from_seconds(local, &d);
    second = CORE_MIN(d.second, 59u);
    r->secondlo = (uint8_t)(second % 10u);
    r->secondhi = (uint8_t)(second / 10u);
    r->minutelo = (uint8_t)(d.minute % 10u);
    r->minutehi = (uint8_t)(d.minute / 10u);
    r->atime = 0;   /* 12 hours, as ares */
    r->meridian = d.hour >= 12u;
    r->hourlo = (uint8_t)(((d.hour + 11u) % 12u + 1u) % 10u);
    r->hourhi = (uint8_t)(((d.hour + 11u) % 12u + 1u) / 10u);
    r->daylo = (uint8_t)(d.day % 10u);
    r->dayhi = (uint8_t)(d.day / 10u);
    r->monthlo = (uint8_t)(d.month % 10u);
    r->monthhi = (uint8_t)(d.month / 10u);
    r->yearlo = (uint8_t)((unsigned)(d.year % 100) % 10u);
    r->yearhi = (uint8_t)((unsigned)(d.year % 100) / 10u);
    r->weekday = (uint8_t)d.weekday;
    r->calendar = 1;
    r->resync = 1;
}

void snes_ertc_reset(SnesErtc *r, EmuTime now)
{
    r->origin = now;
    r->done = 0;
    r->seconds = 0;
    r->select = 0;
    r->state = MODE;
    r->offset = 0;
    r->ready = false;
    r->ready_at = NEVER;
    r->holdtick = false;
}

uint8_t snes_ertc_read(SnesErtc *r, unsigned reg, uint8_t bus, EmuTime now)
{
    run(r, now);
    switch (reg & 3u) {
    case 0: return r->select;
    case 1:
        if (r->select != 1u || !r->ready) {
            return 0;
        }
        if (r->state == WRITE) {
            return r->mdr;
        }
        if (r->state != READ) {
            return 0;
        }
        busy(r);
        return (uint8_t)read_register(r, r->offset++ & 15u);
    case 2: return r->ready ? 0x80u : 0;
    default: return bus;
    }
}

void snes_ertc_write(SnesErtc *r, unsigned reg, uint8_t value, EmuTime now)
{
    value &= 15u;
    run(r, now);
    if ((reg & 3u) == 0) {
        r->select = value & 3u;
        if (r->select != 1u) {   /* the interface reset */
            r->state = MODE;
            r->offset = 0;
            r->resync = 0;
            r->pause = 0;
            r->test = 0;
        }
        r->ready = true;
        r->ready_at = NEVER;
    } else if ((reg & 3u) == 1u && r->select == 1u && r->ready) {
        if (r->state == MODE) {
            if (value != 0x03u && value != 0x0Cu) {
                return;
            }
            r->state = SEEK;
        } else if (r->state == SEEK) {
            r->state = r->mdr == 0x03u ? WRITE : READ;
            r->offset = value;
        } else if (r->state == WRITE) {
            write_register(r, r->offset++ & 15u, value);
        } else {
            return;
        }
        r->mdr = value;
        busy(r);
    }
}

void snes_ertc_save(SnesErtc *r, uint8_t out[SNES_ERTC_SAVE], int64_t host, EmuTime now)
{
    unsigned i;
    run(r, now);
    out[0] = (uint8_t)(r->secondlo | r->secondhi << 4 | r->battery << 7);
    out[1] = (uint8_t)(r->minutelo | r->minutehi << 4 | r->resync << 7);
    out[2] = (uint8_t)(r->hourlo | r->hourhi << 4 | r->meridian << 6 | r->resync << 7);
    out[3] = (uint8_t)(r->daylo | r->dayhi << 4 | r->dayram << 6 | r->resync << 7);
    out[4] = (uint8_t)(r->monthlo | r->monthhi << 4 | r->monthram << 5 | r->resync << 7);
    out[5] = (uint8_t)(r->yearlo | r->yearhi << 4);
    out[6] = (uint8_t)(r->weekday | r->resync << 3 | r->hold << 4 | r->calendar << 5 |
                       r->irqflag << 6 | r->roundseconds << 7);
    out[7] = (uint8_t)(r->irqmask | r->irqduty << 1 | r->irqperiod << 2 | r->pause << 4 |
                       r->stop << 5 | r->atime << 6 | r->test << 7);
    for (i = 0; i < 8u; i++) {
        out[8u + i] = (uint8_t)((uint64_t)host >> (i * 8u));
    }
}

void snes_ertc_load(SnesErtc *r, const uint8_t in[SNES_ERTC_SAVE], int64_t host, EmuTime now)
{
    uint64_t saved = 0, gap;
    unsigned i;
    run(r, now);
    r->secondlo = in[0] & 15u;
    r->secondhi = in[0] >> 4 & 7u;
    r->battery = in[0] >> 7;
    r->minutelo = in[1] & 15u;
    r->minutehi = in[1] >> 4 & 7u;
    r->resync = in[1] >> 7;
    r->hourlo = in[2] & 15u;
    r->hourhi = in[2] >> 4 & 3u;
    r->meridian = in[2] >> 6 & 1u;
    r->daylo = in[3] & 15u;
    r->dayhi = in[3] >> 4 & 3u;
    r->dayram = in[3] >> 6 & 1u;
    r->monthlo = in[4] & 15u;
    r->monthhi = in[4] >> 4 & 1u;
    r->monthram = in[4] >> 5 & 3u;
    r->yearlo = in[5] & 15u;
    r->yearhi = in[5] >> 4;
    r->weekday = in[6] & 7u;
    r->hold = in[6] >> 4 & 1u;
    r->calendar = in[6] >> 5 & 1u;
    r->irqflag = in[6] >> 6 & 1u;
    r->roundseconds = in[6] >> 7;
    r->irqmask = in[7] & 1u;
    r->irqduty = in[7] >> 1 & 1u;
    r->irqperiod = in[7] >> 2 & 3u;
    r->pause = in[7] >> 4 & 1u;
    r->stop = in[7] >> 5 & 1u;
    r->atime = in[7] >> 6 & 1u;
    r->test = in[7] >> 7;
    for (i = 0; i < 8u; i++) {
        saved |= (uint64_t)in[8u + i] << (i * 8u);
    }
    if (host <= (int64_t)saved) {
        return;
    }
    gap = (uint64_t)(host - (int64_t)saved);
    for (; gap >= DAY; gap -= DAY) {
        next_day(r);
    }
    for (; gap >= 3600u; gap -= 3600u) {
        next_hour(r);
    }
    for (; gap >= 60u; gap -= 60u) {
        next_minute(r);
    }
    for (; gap > 0; gap--) {
        next_second(r);
    }
}
