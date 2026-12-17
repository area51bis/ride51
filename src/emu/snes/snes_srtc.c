/*
 * emu/snes/snes_srtc.c - Sharp's S-RTC (see snes_srtc.h).
 */
#include "emu/snes/snes_srtc.h"

#include "core/date.h"

enum { READY, COMMAND, READ, WRITE };

#define DIGITS   13u
#define DAY      86400u
#define EPOCH    1000      /* the year's digits count from it */

static const uint8_t DAYS[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

static bool leap(unsigned year)
{
    return (year % 4u == 0 && year % 100u != 0) || year % 400u == 0;
}

/* ---- Counting, with the chip's carries (a bad date carries as it can) ----------------- */

static void next_year(SnesSrtc *r)
{
    r->year = (r->year + 1u) & 0xFFFu;
}

static void next_month(SnesSrtc *r)
{
    if (r->month++ >= 12u) {
        r->month = 1;
        next_year(r);
    }
}

static void next_day(SnesSrtc *r)
{
    unsigned days = DAYS[(r->month + 11u) % 12u];
    if (r->month == 2u && leap(r->year)) {
        days++;
    }
    if (r->day++ >= days) {
        r->day = 1;
        next_month(r);
    }
}

static void next_hour(SnesSrtc *r)
{
    if (++r->hour >= 24u) {
        r->hour = 0;
        next_day(r);
    }
}

static void next_minute(SnesSrtc *r)
{
    if (++r->minute >= 60u) {
        r->minute = 0;
        next_hour(r);
    }
}

static void next_second(SnesSrtc *r)
{
    if (++r->second >= 60u) {
        r->second = 0;
        next_minute(r);
    }
}

/* `seconds` on, by days, hours, minutes and seconds (the weekday as the chip: kept). */
static void advance(SnesSrtc *r, uint64_t seconds)
{
    for (; seconds >= DAY; seconds -= DAY) {
        next_day(r);
    }
    for (; seconds >= 3600u; seconds -= 3600u) {
        next_hour(r);
    }
    for (; seconds >= 60u; seconds -= 60u) {
        next_minute(r);
    }
    for (; seconds > 0; seconds--) {
        next_second(r);
    }
}

static void run(SnesSrtc *r, EmuTime now)
{
    if (now > r->last + r->master_hz) {
        uint64_t seconds = (now - r->last) / r->master_hz;
        r->last += seconds * r->master_hz;
        advance(r, seconds);
    }
}

/* The weekday of a date from 1000-01-01 (a Wednesday); its fields clamped. */
static unsigned weekday_of(unsigned year, unsigned month, unsigned day)
{
    CoreDate d;
    d.year = (int)CORE_MAX(year, 1000u);
    d.month = CORE_MAX(1u, CORE_MIN(12u, month));
    d.day = CORE_MAX(1u, CORE_MIN(31u, day));
    d.hour = d.minute = d.second = 0;
    d.weekday = 0;
    return (unsigned)(((core_date_to_seconds(&d) / (int64_t)DAY) % 7 + 11) % 7);
}

/* ---- The digits ----------------------------------------------------------------------- */

static unsigned digit(const SnesSrtc *r, unsigned n)
{
    switch (n) {
    case 0: return r->second % 10u;
    case 1: return r->second / 10u;
    case 2: return r->minute % 10u;
    case 3: return r->minute / 10u;
    case 4: return r->hour % 10u;
    case 5: return r->hour / 10u;
    case 6: return r->day % 10u;
    case 7: return r->day / 10u;
    case 8: return r->month;
    case 9: return r->year % 10u;
    case 10: return r->year / 10u % 10u;
    case 11: return r->year / 100u;
    case 12: return r->weekday;
    default: return 0;
    }
}

static unsigned set_tens(unsigned field, unsigned v) { return v * 10u + field % 10u; }
static unsigned set_ones(unsigned field, unsigned v) { return field / 10u * 10u + v; }

static void set_digit(SnesSrtc *r, unsigned n, unsigned v)
{
    switch (n) {
    case 0: r->second = set_ones(r->second, v); break;
    case 1: r->second = set_tens(r->second, v); break;
    case 2: r->minute = set_ones(r->minute, v); break;
    case 3: r->minute = set_tens(r->minute, v); break;
    case 4: r->hour = set_ones(r->hour, v); break;
    case 5: r->hour = set_tens(r->hour, v); break;
    case 6: r->day = set_ones(r->day, v); break;
    case 7: r->day = set_tens(r->day, v); break;
    case 8: r->month = v; break;
    case 9: r->year = set_ones(r->year, v); break;
    case 10: r->year = r->year / 100u * 100u + v * 10u + r->year % 10u; break;
    case 11: r->year = v * 100u + r->year % 100u; break;
    case 12: r->weekday = v; break;
    default: break;
    }
}

/* ---- The chip ------------------------------------------------------------------------- */

void snes_srtc_init(SnesSrtc *r, uint64_t master_hz)
{
    r->master_hz = master_hz;
    snes_srtc_set(r, 0, 0);
    snes_srtc_reset(r, 0);
}

void snes_srtc_set(SnesSrtc *r, int64_t local, EmuTime now)
{
    CoreDate d;
    core_date_from_seconds(local, &d);
    r->second = CORE_MIN(d.second, 59u);
    r->minute = d.minute;
    r->hour = d.hour;
    r->day = d.day;
    r->month = d.month;
    r->year = (unsigned)(d.year - EPOCH) & 0xFFFu;
    r->weekday = d.weekday;
    r->last = now;
}

void snes_srtc_reset(SnesSrtc *r, EmuTime now)
{
    run(r, now);
    r->state = READ;
    r->index = -1;
}

uint8_t snes_srtc_read(SnesSrtc *r, unsigned reg, uint8_t bus, EmuTime now)
{
    if (reg & 1u) {
        return bus;
    }
    if (r->state != READ) {
        return 0;
    }
    run(r, now);
    if (r->index < 0 || r->index >= (int)DIGITS) {
        r->index = r->index < 0 ? 0 : -1;
        return 15;
    }
    return (uint8_t)digit(r, (unsigned)r->index++);
}

void snes_srtc_write(SnesSrtc *r, unsigned reg, uint8_t value, EmuTime now)
{
    value &= 15u;
    if (!(reg & 1u) || value == 0x0Fu) {
        return;
    }
    run(r, now);
    if (value == 0x0Du) {
        r->state = READ;
        r->index = -1;
    } else if (value == 0x0Eu) {
        r->state = COMMAND;
    } else if (r->state == COMMAND) {
        r->state = value == 0 ? WRITE : READY;
        r->index = value == 0 ? 0 : -1;
        if (value == 4u) {
            r->second = r->minute = r->hour = r->day = r->month = r->year = r->weekday = 0;
        }
    } else if (r->state == WRITE && r->index >= 0 && r->index < 12) {
        set_digit(r, (unsigned)r->index++, value);
        if (r->index == 12) {
            r->weekday = weekday_of(EPOCH + r->year, r->month, r->day);
        }
    }
}

void snes_srtc_save(SnesSrtc *r, uint8_t out[SNES_SRTC_SAVE], int64_t host, EmuTime now)
{
    unsigned i;
    run(r, now);
    for (i = 0; i < 8u; i++) {
        out[i] = (uint8_t)(digit(r, i * 2u) | digit(r, i * 2u + 1u) << 4);
        out[8u + i] = (uint8_t)((uint64_t)host >> (i * 8u));
    }
}

void snes_srtc_load(SnesSrtc *r, const uint8_t in[SNES_SRTC_SAVE], int64_t host, EmuTime now)
{
    uint64_t saved = 0;
    unsigned i;
    for (i = 0; i < 8u; i++) {
        set_digit(r, i * 2u, in[i] & 15u);
        set_digit(r, i * 2u + 1u, in[i] >> 4);
        saved |= (uint64_t)in[8u + i] << (i * 8u);
    }
    r->last = now;
    if (host > (int64_t)saved) {
        advance(r, (uint64_t)(host - (int64_t)saved));
    }
}
