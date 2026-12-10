/*
 * emu/pc/pc_rtc.c - The MC146818 clock and CMOS memory.
 */
#include "emu/pc/pc_rtc.h"

#include "core/assert.h"
#include "core/date.h"

#include <string.h>

enum {
    REG_SECONDS = 0x00, REG_SECONDS_ALARM, REG_MINUTES, REG_MINUTES_ALARM, REG_HOURS,
    REG_HOURS_ALARM, REG_WEEKDAY, REG_DAY, REG_MONTH, REG_YEAR,
    REG_A = 0x0A, REG_B, REG_C, REG_D,
    REG_CENTURY = 0x32
};

enum { A_UIP = 0x80 };
enum { B_SET = 0x80, B_PIE = 0x40, B_AIE = 0x20, B_UIE = 0x10, B_BINARY = 0x04, B_24H = 0x02 };
enum { C_IRQF = 0x80, C_PF = 0x40, C_AF = 0x20, C_UF = 0x10 };

/* ---- Time --------------------------------------------------------------- */

static EmuTime now(const PcRtc *r)
{
    return emu_sched_now(r->sched);
}

int64_t pc_rtc_seconds(const PcRtc *r)
{
    return r->start + r->offset + (int64_t)((now(r) - r->power_on) / r->master_hz);
}

static uint8_t encode(const PcRtc *r, unsigned v)
{
    return (r->ram[REG_B] & B_BINARY) ? (uint8_t)v : (uint8_t)(v / 10 << 4 | v % 10);
}

static unsigned decode(const PcRtc *r, uint8_t v)
{
    return (r->ram[REG_B] & B_BINARY) ? v : (unsigned)(v >> 4) * 10 + (v & 15);
}

static uint8_t encode_hour(const PcRtc *r, unsigned hour)
{
    unsigned h12;
    if (r->ram[REG_B] & B_24H) {
        return encode(r, hour);
    }
    h12 = hour % 12 == 0 ? 12 : hour % 12;
    return (uint8_t)(encode(r, h12) | (hour >= 12 ? 0x80 : 0));
}

static unsigned decode_hour(const PcRtc *r, uint8_t v)
{
    unsigned h;
    if (r->ram[REG_B] & B_24H) {
        return decode(r, v);
    }
    h = decode(r, (uint8_t)(v & 0x7F)) % 12;
    return (v & 0x80) ? h + 12 : h;
}

/* The value of time register `reg` now. */
static uint8_t time_register(const PcRtc *r, unsigned reg)
{
    CoreDate d;
    core_date_from_seconds(pc_rtc_seconds(r), &d);
    switch (reg) {
    case REG_SECONDS: return encode(r, d.second);
    case REG_MINUTES: return encode(r, d.minute);
    case REG_HOURS:   return encode_hour(r, d.hour);
    case REG_WEEKDAY: return encode(r, d.weekday + 1);
    case REG_DAY:     return encode(r, d.day);
    case REG_MONTH:   return encode(r, d.month);
    case REG_YEAR:    return encode(r, (unsigned)(d.year % 100));
    default:          return encode(r, (unsigned)(d.year / 100));   /* century */
    }
}

/* A program writes a time register: the clock moves to the new time. */
static void set_time_register(PcRtc *r, unsigned reg, uint8_t v)
{
    CoreDate d;
    int64_t before = pc_rtc_seconds(r);
    core_date_from_seconds(before, &d);
    switch (reg) {
    case REG_SECONDS: d.second = decode(r, v) % 60; break;
    case REG_MINUTES: d.minute = decode(r, v) % 60; break;
    case REG_HOURS:   d.hour = decode_hour(r, v) % 24; break;
    case REG_WEEKDAY: return;   /* follows from the date */
    case REG_DAY:     d.day = decode(r, v); break;
    case REG_MONTH:   d.month = decode(r, v); break;
    case REG_YEAR:    d.year = d.year / 100 * 100 + (int)(decode(r, v) % 100); break;
    default:          d.year = (int)decode(r, v) * 100 + d.year % 100; break;
    }
    if (d.month < 1 || d.month > 12 || d.day < 1 || d.day > 31) {
        return;
    }
    r->offset += core_date_to_seconds(&d) - before;
}

/* ---- Interrupts --------------------------------------------------------- */

static void raise_flags(PcRtc *r, uint8_t flags)
{
    uint8_t enabled = (uint8_t)((r->ram[REG_B] & (B_PIE | B_AIE | B_UIE)));
    r->flags |= flags;
    if ((r->flags & enabled) != 0 && !(r->flags & C_IRQF)) {
        r->flags |= C_IRQF;
        r->irq8(r->user, true);
    }
}

/* Rate selector of register A: 3-15 give 32768 >> (rate - 1) Hz, 1 and
 * 2 give 256 and 128 Hz; 0 is off. */
static void schedule_periodic(PcRtc *r)
{
    unsigned rate = r->ram[REG_A] & 15;
    uint64_t hz, tick;
    if (!(r->ram[REG_B] & B_PIE) || rate == 0) {
        emu_sched_cancel(r->sched, r->periodic_event);
        return;
    }
    hz = rate <= 2 ? 256u >> (rate - 1) : 32768u >> (rate - 1);
    emu_clock_init(&r->periodic, hz, 1, r->master_hz);
    tick = emu_clock_ticks(&r->periodic, now(r));
    emu_sched_at(r->sched, r->periodic_event, emu_clock_time(&r->periodic, tick + 1));
}

static void periodic(void *user, EmuTime when)
{
    PcRtc *r = (PcRtc *)user;
    CORE_UNUSED(when);
    raise_flags(r, C_PF);
    schedule_periodic(r);
}

static void schedule_second(PcRtc *r)
{
    if (!(r->ram[REG_B] & (B_AIE | B_UIE)) || (r->ram[REG_B] & B_SET)) {
        emu_sched_cancel(r->sched, r->second_event);
        return;
    }
    uint64_t elapsed = now(r) - r->power_on;
    emu_sched_at(r->sched, r->second_event,
                 r->power_on + (elapsed / r->master_hz + 1) * r->master_hz);
}

/* An alarm register matches when equal, or "don't care" (C0h-FFh). */
static bool alarm_matches(const PcRtc *r, unsigned alarm, unsigned reg)
{
    uint8_t a = r->ram[alarm];
    return a >= 0xC0 || a == time_register(r, reg);
}

static void second(void *user, EmuTime when)
{
    PcRtc *r = (PcRtc *)user;
    uint8_t flags = C_UF;
    CORE_UNUSED(when);
    if (alarm_matches(r, REG_SECONDS_ALARM, REG_SECONDS) &&
        alarm_matches(r, REG_MINUTES_ALARM, REG_MINUTES) &&
        alarm_matches(r, REG_HOURS_ALARM, REG_HOURS)) {
        flags |= C_AF;
    }
    raise_flags(r, flags);
    schedule_second(r);
}

/* ---- Object ------------------------------------------------------------- */

void pc_rtc_init(PcRtc *r, EmuSched *sched, uint64_t master_hz, int64_t start,
                 void (*irq8)(void *user, bool level), void *user)
{
    CORE_ASSERT(irq8 != NULL && master_hz != 0);
    memset(r, 0, sizeof(*r));
    r->sched = sched;
    r->master_hz = master_hz;
    r->start = start;
    r->power_on = now(r);
    r->irq8 = irq8;
    r->user = user;
    r->periodic_event = emu_sched_add(sched, "rtc periodic", periodic, r);
    r->second_event = emu_sched_add(sched, "rtc second", second, r);
    pc_rtc_reset(r, 640, 0);
}

static void checksum(PcRtc *r)
{
    unsigned sum = 0, i;
    for (i = 0x10; i <= 0x2D; i++) {
        sum += r->ram[i];
    }
    r->ram[0x2E] = (uint8_t)(sum >> 8);
    r->ram[0x2F] = (uint8_t)sum;
}

void pc_rtc_reset(PcRtc *r, unsigned base_kb, unsigned ext_kb)
{
    unsigned ext = ext_kb > 0xFFFF ? 0xFFFF : ext_kb;
    memset(r->ram, 0, sizeof(r->ram));
    r->ram[REG_A] = 0x26;               /* 32.768 kHz time base, 1024 Hz periodic rate */
    r->ram[REG_B] = B_24H;              /* BCD, 24 hours, no interrupts */
    r->ram[REG_D] = 0x80;               /* battery good */
    r->ram[0x14] = 0x00;                /* equipment: no diskette, VGA, no coprocessor */
    r->ram[0x15] = (uint8_t)base_kb;
    r->ram[0x16] = (uint8_t)(base_kb >> 8);
    r->ram[0x17] = r->ram[0x30] = (uint8_t)ext;
    r->ram[0x18] = r->ram[0x31] = (uint8_t)(ext >> 8);
    checksum(r);
    r->flags = 0;
    r->index = 0;
    r->nmi_masked = false;
    r->irq8(r->user, false);
    schedule_periodic(r);
    schedule_second(r);
}

uint8_t pc_rtc_read(PcRtc *r, unsigned port, bool take)
{
    unsigned reg = r->index;
    uint8_t v;
    if (port == 0x70) {
        return 0xFF;   /* the index register is write-only */
    }
    switch (reg) {
    case REG_SECONDS: case REG_MINUTES: case REG_HOURS: case REG_WEEKDAY:
    case REG_DAY: case REG_MONTH: case REG_YEAR: case REG_CENTURY:
        return time_register(r, reg);
    case REG_A: {
        /* Update in progress during the last 244 µs of the second. */
        uint64_t frac = (now(r) - r->power_on) % r->master_hz;
        bool uip = !(r->ram[REG_B] & B_SET) && frac >= r->master_hz - r->master_hz * 244 / 1000000;
        return (uint8_t)((r->ram[REG_A] & 0x7F) | (uip ? A_UIP : 0));
    }
    case REG_C:
        v = r->flags;
        if (take) {
            r->flags = 0;
            r->irq8(r->user, false);
        }
        return v;
    default:
        return r->ram[reg & 0x7F];
    }
}

void pc_rtc_write(PcRtc *r, unsigned port, uint8_t v)
{
    unsigned reg = r->index;
    if (port == 0x70) {
        r->index = v & 0x7F;
        r->nmi_masked = (v & 0x80) != 0;
        return;
    }
    switch (reg) {
    case REG_SECONDS: case REG_MINUTES: case REG_HOURS: case REG_WEEKDAY:
    case REG_DAY: case REG_MONTH: case REG_YEAR: case REG_CENTURY:
        set_time_register(r, reg, v);
        break;
    case REG_A:
        r->ram[REG_A] = v & 0x7F;
        schedule_periodic(r);
        break;
    case REG_B:
        r->ram[REG_B] = (v & B_SET) ? (uint8_t)(v & ~B_UIE) : v;
        schedule_periodic(r);
        schedule_second(r);
        break;
    case REG_C:
    case REG_D:
        break;   /* read-only */
    default:
        r->ram[reg] = v;
        break;
    }
}
