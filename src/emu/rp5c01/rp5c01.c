/*
 * emu/rp5c01/rp5c01.c - The RP5C01 clock (see rp5c01.h).
 */
#include "emu/rp5c01/rp5c01.h"

#include "core/date.h"

#include <string.h>

#define FREQ          16384u    /* the chip's ticks a second */
#define REG_MODE      13u
#define REG_TEST      14u
#define REG_RESET     15u
#define MODE_BLOCK    0x03u
#define MODE_TIMER    0x08u
#define TEST_SECONDS  0x01u
#define TEST_MINUTES  0x02u
#define TEST_DAYS     0x04u
#define TEST_YEARS    0x08u
#define RESET_ALARM   0x01u
#define RESET_FRACTION 0x02u
#define TIME          0u        /* the blocks */
#define ALARM         1u
#define ALARM_24H     10u       /* block 1's registers */
#define ALARM_LEAP    11u
#define YEAR_BASE     1980

/* The bits each register has (0: none); the rest are not stored and read 0. */
static const uint8_t MASK[RP5C01_BLOCKS][RP5C01_REGISTERS] = {
    { 0xF, 0x7, 0xF, 0x7, 0xF, 0x3, 0x7, 0xF, 0x3, 0xF, 0x1, 0xF, 0xF },
    { 0x0, 0x0, 0xF, 0x7, 0xF, 0x3, 0x7, 0xF, 0x3, 0x0, 0x1, 0x3, 0x0 },
    { 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF },
    { 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF, 0xF },
};

/* Days in month `month` (from 0), February's 29 when the leap counter is 0. */
static int days_in_month(int month, int leap)
{
    static const uint8_t DAYS[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    month = ((month % 12) + 12) % 12;
    return month == 1 && leap == 0 ? 29 : DAYS[month];
}

static bool hours_24(const Rp5c01 *r)
{
    return (r->regs[ALARM][ALARM_24H] & 1u) != 0;
}

/* The counters into block 0's digits (12 hours: PM is 20 in the tens). */
static void counters_to_regs(Rp5c01 *r)
{
    uint8_t *t = r->regs[TIME];
    int hours = !hours_24(r) && r->hours >= 12 ? r->hours - 12 + 20 : r->hours;
    t[0] = (uint8_t)(r->seconds % 10);
    t[1] = (uint8_t)(r->seconds / 10);
    t[2] = (uint8_t)(r->minutes % 10);
    t[3] = (uint8_t)(r->minutes / 10);
    t[4] = (uint8_t)(hours % 10);
    t[5] = (uint8_t)(hours / 10);
    t[6] = (uint8_t)r->day_week;
    t[7] = (uint8_t)((r->days + 1) % 10);
    t[8] = (uint8_t)((r->days + 1) / 10);
    t[9] = (uint8_t)((r->months + 1) % 10);
    t[10] = (uint8_t)((r->months + 1) / 10);
    t[11] = (uint8_t)(r->years % 10);
    t[12] = (uint8_t)(r->years / 10);
    r->regs[ALARM][ALARM_LEAP] = (uint8_t)r->leap;
}

/* Block 0's digits into the counters, out of range as they may be. */
static void regs_to_counters(Rp5c01 *r)
{
    const uint8_t *t = r->regs[TIME];
    r->seconds = t[0] + 10 * t[1];
    r->minutes = t[2] + 10 * t[3];
    r->hours = t[4] + 10 * t[5];
    if (!hours_24(r) && r->hours >= 20) {
        r->hours = r->hours - 20 + 12;
    }
    r->day_week = t[6];
    r->days = t[7] + 10 * t[8] - 1;
    r->months = t[9] + 10 * t[10] - 1;
    r->years = t[11] + 10 * t[12];
    r->leap = r->regs[ALARM][ALARM_LEAP];
}

/* 16384 Hz ticks at master time `now`. */
static uint64_t ticks_at(const Rp5c01 *r, EmuTime now)
{
    return now / r->hz * FREQ + now % r->hz * FREQ / r->hz;
}

/* The counters carried up to `now`, as the chip carries them (a test bit makes a carry the
 * ticks elapsed). */
static void update(Rp5c01 *r, EmuTime now)
{
    uint64_t ticks = ticks_at(r, now);
    unsigned elapsed = (unsigned)(ticks - r->reference);
    int carry;
    r->reference = ticks;
    if (r->mode & MODE_TIMER) {
        r->fraction += elapsed;
    }
    r->seconds += (r->test & TEST_SECONDS) ? (int)elapsed : (int)(r->fraction / FREQ);
    r->minutes += (r->test & TEST_MINUTES) ? (int)elapsed : r->seconds / 60;
    r->hours += r->minutes / 60;
    carry = (r->test & TEST_DAYS) ? (int)elapsed : r->hours / 24;
    if (carry != 0) {
        r->days += carry;
        r->day_week += carry;
        while (r->days >= days_in_month(r->months, r->leap)) {
            r->days -= days_in_month(r->months, r->leap);
            r->months++;
        }
    }
    carry = (r->test & TEST_YEARS) ? (int)elapsed : r->months / 12;
    r->years += carry;
    r->leap += carry;
    r->fraction %= FREQ;
    r->seconds %= 60;
    r->minutes %= 60;
    r->hours %= 24;
    r->day_week %= 7;
    r->months %= 12;
    r->years %= 100;
    r->leap %= 4;
    counters_to_regs(r);
}

void rp5c01_init(Rp5c01 *r, uint64_t master_hz)
{
    memset(r, 0, sizeof *r);
    r->hz = master_hz;
    rp5c01_set_time(r, (int64_t)3652 * 86400, 0);   /* 1980-01-01 */
    rp5c01_reset(r, 0);
}

void rp5c01_set_time(Rp5c01 *r, int64_t local_seconds, EmuTime now)
{
    CoreDate d;
    core_date_from_seconds(local_seconds, &d);
    r->reference = ticks_at(r, now);
    r->fraction = 0;
    r->seconds = (int)d.second;
    r->minutes = (int)d.minute;
    r->hours = (int)d.hour;
    r->day_week = (int)d.weekday;
    r->days = (int)d.day - 1;
    r->months = (int)d.month - 1;
    r->years = ((d.year - YEAR_BASE) % 100 + 100) % 100;
    r->leap = d.year % 4;
    counters_to_regs(r);
}

void rp5c01_reset(Rp5c01 *r, EmuTime now)
{
    r->mode = MODE_TIMER;
    r->test = 0;
    r->latch = 0;
    update(r, now);
}

uint8_t rp5c01_read(Rp5c01 *r, unsigned port, EmuTime now)
{
    unsigned block = r->mode & MODE_BLOCK;
    if ((port & 1u) == 0) {
        return 0xFF;
    }
    if (r->latch == REG_MODE) {
        return (uint8_t)(0xF0u | r->mode);
    }
    if (r->latch > REG_MODE) {
        return 0xFF;                    /* test and reset: written only */
    }
    if (block <= ALARM) {
        update(r, now);
    }
    return (uint8_t)(0xF0u | (r->regs[block][r->latch] & MASK[block][r->latch]));
}

void rp5c01_write(Rp5c01 *r, unsigned port, uint8_t value, EmuTime now)
{
    unsigned block = r->mode & MODE_BLOCK, i;
    value &= 0x0Fu;
    if ((port & 1u) == 0) {
        r->latch = value;
        return;
    }
    switch (r->latch) {
    case REG_MODE:
        update(r, now);
        r->mode = value;
        break;
    case REG_TEST:
        update(r, now);
        r->test = value;
        break;
    case REG_RESET:
        if (value & RESET_ALARM) {
            for (i = 2; i <= 8; i++) {
                r->regs[ALARM][i] = 0;
            }
        }
        if (value & RESET_FRACTION) {
            r->fraction = 0;
        }
        break;
    default:
        if (block <= ALARM) {
            update(r, now);
        }
        r->regs[block][r->latch] = (uint8_t)(value & MASK[block][r->latch]);
        if (block <= ALARM) {
            regs_to_counters(r);
        }
        break;
    }
}

void rp5c01_memory(const Rp5c01 *r, uint8_t out[RP5C01_MEMORY])
{
    memcpy(out, r->regs, RP5C01_MEMORY);
}

void rp5c01_set_memory(Rp5c01 *r, const uint8_t in[RP5C01_MEMORY])
{
    unsigned b, i;
    for (b = 0; b < RP5C01_BLOCKS; b++) {
        for (i = 0; i < RP5C01_REGISTERS; i++) {
            r->regs[b][i] = (uint8_t)(in[b * RP5C01_REGISTERS + i] & MASK[b][i]);
        }
    }
    regs_to_counters(r);
}
