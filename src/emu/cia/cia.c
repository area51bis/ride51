/*
 * emu/cia/cia.c - The CIA 6526 and 8521 (see cia.h).
 *
 * A timer's pipeline is a byte of stages, shifted once a cycle: COUNT0 enters while it counts
 * φ2 (started), reaches COUNT2 two cycles later, and the cycle COUNT2 is there the counter
 * counts; LOAD0 (a forced load) reaches LOAD1 the next cycle and loads the latch then. A load
 * (forced or an underflow's) keeps the next cycle from counting. Pulses that count (CNT's
 * rises, timer A's underflows for timer B) put COUNT1 in: the counter at 0 underflows then, or
 * counts the next cycle.
 */
#include "emu/cia/cia.h"

#include <string.h>

#define COUNT0 0x01u
#define COUNT1 0x02u
#define COUNT2 0x04u
#define LOAD0  0x08u
#define LOAD1  0x10u
#define KEPT   (COUNT1 | COUNT2 | LOAD1)   /* what a shift keeps: the stages after the first */

#define CR_START   0x01u
#define CR_PBON    0x02u
#define CR_TOGGLE  0x04u
#define CR_ONESHOT 0x08u
#define CR_LOAD    0x10u
#define CRA_CNT    0x20u   /* timer A counts CNT's rises */
#define CRA_SPOUT  0x40u   /* the serial port sends */
#define CRA_50HZ   0x80u   /* the time of day's tenth is five ticks */
#define CRB_MODE   0x60u   /* timer B counts: φ2, CNT, A's underflows, those with CNT high */
#define CRB_CNT    0x20u
#define CRB_TA     0x40u
#define CRB_ALARM  0x80u   /* the time of day's writes set the alarm */

#define SHIFT_EDGES 16u    /* CNT's edges a byte sent: two a bit */
#define NO_SKIP     0xFFFFFFFFu

/* ---- The time of day ------------------------------------------------------------- */

static EmuTime tick_time(const Cia *c, uint64_t tick)
{
    return tick * c->cycle_hz / c->power_hz;
}

/* A BCD digit pair counted up (the chip's: each nibble carries at 9). */
static uint8_t bcd_up(uint8_t v)
{
    return (uint8_t)((v & 0x0Fu) == 9u ? (v & 0xF0u) + 0x10u : v + 1u);
}

static void tod_check_alarm(Cia *c, EmuTime cycle);

static void tod_tick(Cia *c, EmuTime cycle)
{
    uint8_t hours;
    if (c->stopped || ++c->tod_div < ((c->ta.cr & CRA_50HZ) != 0 ? 5u : 6u)) {
        return;
    }
    c->tod_div = 0;
    c->tod[0] = (uint8_t)((c->tod[0] + 1u) & 0x0Fu);
    if (c->tod[0] == 10u) {
        c->tod[0] = 0;
        c->tod[1] = bcd_up(c->tod[1]);
        if (c->tod[1] == 0x60u) {
            c->tod[1] = 0;
            c->tod[2] = bcd_up(c->tod[2]);
            if (c->tod[2] == 0x60u) {
                c->tod[2] = 0;
                hours = (uint8_t)(c->tod[3] & 0x1Fu);
                if (hours == 0x11u) {
                    c->tod[3] = (uint8_t)((c->tod[3] & 0x80u) ^ 0x92u);   /* 12, PM flipped */
                } else if (hours == 0x12u) {
                    c->tod[3] = (uint8_t)((c->tod[3] & 0x80u) | 0x01u);
                } else {
                    c->tod[3] = (uint8_t)((c->tod[3] & 0x80u) | bcd_up(hours));
                }
            }
        }
    }
    tod_check_alarm(c, cycle);
}

/* ---- Interrupts ------------------------------------------------------------------ */

/* Flags set in cycle `cycle`: /IRQ falls after the chip's delay if one is enabled. */
static void raise(Cia *c, uint8_t flags, EmuTime cycle)
{
    c->icr |= flags;
    if ((c->icr & c->mask) != 0 && c->irq_at == EMU_TIME_NEVER) {
        c->irq_at = cycle + (c->model == CIA_6526 ? 2u : 1u);
    }
}

static void tod_check_alarm(Cia *c, EmuTime cycle)
{
    if (memcmp(c->tod, c->alarm, sizeof c->tod) == 0) {
        raise(c, CIA_INT_TOD, cycle);
    }
}

/* ---- The timers -------------------------------------------------------------------- */

/* The stages a timer's pipeline holds while it counts φ2 steadily (or holds none). */
static uint8_t steady(const CiaTimer *t)
{
    return (t->feed & COUNT0) != 0 ? (uint8_t)(COUNT0 | COUNT1 | COUNT2) : 0u;
}

/* A cycle of a timer; true if it underflowed: at 0 with a count to come (reaching 0 as it
 * counts φ2, or the pulse that would count past 0), it reloads the latch instead, and the next
 * cycle does not count. */
static bool timer_step(CiaTimer *t)
{
    bool under = false, hold = false;
    t->pulse = false;
    if ((t->delay & COUNT2) != 0 && t->counter != 0) {
        t->counter--;
    }
    if (t->counter == 0 && (t->delay & COUNT1) != 0) {
        under = true;
        hold = true;
        t->counter = t->latch;
        t->pulse = true;
        t->toggle = !t->toggle;
        if ((t->cr & CR_ONESHOT) != 0) {
            t->cr &= (uint8_t)~CR_START;
            t->feed &= (uint8_t)~COUNT0;
            t->delay &= (uint8_t)~(COUNT0 | COUNT1);
        }
    }
    if ((t->delay & LOAD1) != 0) {
        t->counter = t->latch;
        hold = true;
    }
    t->delay = (uint8_t)(((t->delay << 1) & KEPT) | t->feed);
    if (hold) {
        t->delay &= (uint8_t)~COUNT2;
    }
    return under;
}

/* Whether timer B counts timer A's underflows (with CNT high, if its mode says). */
static bool b_counts_a(const Cia *c)
{
    uint8_t mode = (uint8_t)(c->tb.cr & CRB_MODE);
    return (c->tb.cr & CR_START) != 0 && (mode == CRB_TA || (mode == CRB_MODE && c->cnt));
}

/* Timer A's underflow sends the serial port's next edge. */
static void shift_out(Cia *c, EmuTime cycle)
{
    if ((c->ta.cr & CRA_SPOUT) == 0 || c->shift_count == 0) {
        return;
    }
    if (--c->shift_count == 0) {
        raise(c, CIA_INT_SP, cycle);
        if (c->sdr_pending) {
            c->sdr_pending = false;
            c->shifter = c->sdr;
            c->shift_count = SHIFT_EDGES;
        }
    } else if ((c->shift_count & 1u) == 0) {
        c->shifter = (uint8_t)(c->shifter << 1);
    }
}

/* Cycle `cycle` of the chip. */
static void step(Cia *c, EmuTime cycle)
{
    uint8_t flags = 0;
    if (cycle == c->tick_at) {
        tod_tick(c, cycle);
        c->tick++;
        c->tick_at = tick_time(c, c->tick);
    }
    if (timer_step(&c->ta)) {
        flags |= CIA_INT_TA;
        shift_out(c, cycle);
        if (b_counts_a(c)) {
            c->tb.delay |= COUNT1;
        }
    }
    if (timer_step(&c->tb)) {
        flags |= CIA_INT_TB;
    }
    if (flags != 0) {
        raise(c, flags, cycle);
    }
}

/* How many cycles from now nothing but the counters' counting happens (0: a step is needed). */
static uint64_t quiet(const Cia *c)
{
    uint64_t n = c->tick_at - c->now;
    const CiaTimer *timers[2];
    unsigned i;
    timers[0] = &c->ta;
    timers[1] = &c->tb;
    if (c->ta.pulse || c->tb.pulse || c->ta.delay != steady(&c->ta)
        || c->tb.delay != steady(&c->tb)) {
        return 0;
    }
    for (i = 0; i < 2; i++) {
        if ((timers[i]->delay & COUNT2) != 0 && timers[i]->counter <= n) {
            n = timers[i]->counter != 0 ? timers[i]->counter - 1u : 0u;
        }
    }
    return n;
}

/* Runs up to `until`; with `irq`, stops once /IRQ has a time. */
static void run(Cia *c, EmuTime until, bool irq)
{
    while (c->now < until && !(irq && c->irq_at != EMU_TIME_NEVER)) {
        uint64_t n = quiet(c);
        if (n == 0) {
            step(c, c->now);
            c->now++;
            continue;
        }
        if (n > until - c->now) {
            n = until - c->now;
        }
        if ((c->ta.delay & COUNT2) != 0) {
            c->ta.counter = (uint16_t)(c->ta.counter - n);
        }
        if ((c->tb.delay & COUNT2) != 0) {
            c->tb.counter = (uint16_t)(c->tb.counter - n);
        }
        c->now += n;
    }
}

void cia_sync(Cia *c, EmuTime now)
{
    run(c, now, false);
}

EmuTime cia_irq_at(const Cia *c, EmuTime horizon)
{
    Cia ahead;
    if (c->irq_at != EMU_TIME_NEVER) {
        return c->irq_at;
    }
    if ((c->mask & (CIA_INT_TA | CIA_INT_TB | CIA_INT_TOD | CIA_INT_SP)) == 0) {
        return EMU_TIME_NEVER;
    }
    ahead = *c;
    run(&ahead, horizon, true);
    return ahead.irq_at <= horizon ? ahead.irq_at : EMU_TIME_NEVER;
}

/* ---- Registers ------------------------------------------------------------------- */

void cia_init(Cia *c, CiaModel model, const CiaBus *bus, uint64_t cycle_hz, uint32_t power_hz)
{
    memset(c, 0, sizeof *c);
    c->model = model;
    c->bus = *bus;
    c->cycle_hz = cycle_hz;
    c->power_hz = power_hz;
    cia_reset(c, 0);
}

void cia_reset(Cia *c, EmuTime now)
{
    unsigned port;
    cia_sync(c, now);
    memset(&c->ta, 0, sizeof c->ta);
    memset(&c->tb, 0, sizeof c->tb);
    c->ta.latch = c->ta.counter = 0xFFFFu;
    c->tb.latch = c->tb.counter = 0xFFFFu;
    memset(c->pr, 0, sizeof c->pr);
    memset(c->ddr, 0, sizeof c->ddr);
    c->icr = 0;
    c->mask = 0;
    c->irq_at = EMU_TIME_NEVER;
    c->cnt = true;
    c->sdr = c->shifter = 0;
    c->shift_count = 0;
    c->sdr_pending = false;
    c->bits_in = 0;
    memset(c->tod, 0, sizeof c->tod);
    c->tod[3] = 0x01u;
    memset(c->alarm, 0, sizeof c->alarm);
    c->latched = false;
    c->stopped = true;
    c->tod_div = 0;
    c->tick = (now * c->power_hz) / c->cycle_hz + 1u;
    c->tick_at = tick_time(c, c->tick);
    for (port = 0; port < 2; port++) {
        if (c->bus.out != NULL) {
            c->bus.out(c->bus.user, port, 0xFFu);
        }
    }
}

uint8_t cia_port_out(const Cia *c, unsigned port)
{
    uint8_t v = (uint8_t)((c->pr[port] & c->ddr[port]) | (uint8_t)~c->ddr[port]);
    const CiaTimer *timers[2];
    unsigned i;
    if (port == 0) {
        return v;
    }
    timers[0] = &c->ta;
    timers[1] = &c->tb;
    for (i = 0; i < 2; i++) {
        const CiaTimer *t = timers[i];
        if ((t->cr & CR_PBON) != 0) {
            bool high = (t->cr & CR_TOGGLE) != 0 ? t->toggle : t->pulse;
            uint8_t bit = (uint8_t)(0x40u << i);
            v = (uint8_t)(high ? v | bit : v & ~bit);
        }
    }
    return v;
}

static uint8_t port_in(const Cia *c, unsigned port)
{
    uint8_t driven = cia_port_out(c, port);
    return c->bus.in != NULL ? c->bus.in(c->bus.user, port, driven) : driven;
}

static uint8_t timer_byte(const CiaTimer *t, unsigned reg)
{
    return (uint8_t)((reg & 1u) != 0 ? t->counter >> 8 : t->counter & 0xFFu);
}

uint8_t cia_peek(const Cia *c, unsigned reg, EmuTime now)
{
    Cia at = *c;
    reg &= 0x0Fu;
    cia_sync(&at, now);
    switch (reg) {
    case CIA_PRA:
    case CIA_PRB:
        return port_in(&at, reg);
    case CIA_DDRA:
    case CIA_DDRB:
        return at.ddr[reg - CIA_DDRA];
    case CIA_TALO:
    case CIA_TAHI:
        return timer_byte(&at.ta, reg);
    case CIA_TBLO:
    case CIA_TBHI:
        return timer_byte(&at.tb, reg);
    case CIA_SDR:
        return at.sdr;
    case CIA_ICR:
        return (uint8_t)(at.icr | (at.irq_at <= now ? CIA_INT_IRQ : 0u));
    case CIA_CRA:
        return at.ta.cr;
    case CIA_CRB:
        return at.tb.cr;
    default:
        return (at.latched ? at.latch : at.tod)[reg - CIA_TOD10];
    }
}

uint8_t cia_read(Cia *c, unsigned reg, EmuTime now)
{
    uint8_t v;
    reg &= 0x0Fu;
    cia_sync(c, now);
    v = cia_peek(c, reg, now);
    if (reg == CIA_ICR) {
        c->icr = 0;
        c->irq_at = EMU_TIME_NEVER;
    } else if (reg == CIA_TODH && !c->latched) {
        memcpy(c->latch, c->tod, sizeof c->latch);
        c->latched = true;
    } else if (reg == CIA_TOD10) {
        c->latched = false;
    }
    return v;
}

/* A control register written: the start bit, the forced load, the inputs. */
static void write_control(CiaTimer *t, uint8_t value, bool counts_phi2)
{
    bool was = (t->cr & CR_START) != 0, start = (value & CR_START) != 0;
    if (start && !was) {
        t->toggle = true;
    }
    if (start && counts_phi2) {
        t->feed |= COUNT0;
        t->delay |= COUNT0;
    } else {
        t->feed &= (uint8_t)~COUNT0;
        t->delay &= (uint8_t)~(COUNT0 | COUNT1);
    }
    if ((value & CR_LOAD) != 0) {
        t->delay |= LOAD0;
    }
    t->cr = (uint8_t)(value & ~CR_LOAD);
}

static void write_tod(Cia *c, unsigned i, uint8_t value, EmuTime now)
{
    static const uint8_t MASKS[4] = { 0x0Fu, 0x7Fu, 0x7Fu, 0x9Fu };
    value &= MASKS[i];
    if ((c->tb.cr & CRB_ALARM) != 0) {
        c->alarm[i] = value;
    } else {
        if (i == 3u && (value & 0x1Fu) == 0x12u) {
            value ^= 0x80u;
        }
        c->tod[i] = value;
        if (i == 3u) {
            c->stopped = true;
        } else if (i == 0u && c->stopped) {
            c->stopped = false;
            c->tod_div = 0;
        }
    }
    tod_check_alarm(c, now);
}

void cia_write(Cia *c, unsigned reg, uint8_t value, EmuTime now)
{
    reg &= 0x0Fu;
    cia_sync(c, now);
    switch (reg) {
    case CIA_PRA:
    case CIA_PRB:
    case CIA_DDRA:
    case CIA_DDRB:
        if (reg < CIA_DDRA) {
            c->pr[reg] = value;
        } else {
            c->ddr[reg - CIA_DDRA] = value;
        }
        if (c->bus.out != NULL) {
            c->bus.out(c->bus.user, reg & 1u, cia_port_out(c, reg & 1u));
        }
        break;
    case CIA_TALO:
    case CIA_TBLO:
    case CIA_TAHI:
    case CIA_TBHI: {
        CiaTimer *t = reg < CIA_TBLO ? &c->ta : &c->tb;
        if ((reg & 1u) != 0) {
            t->latch = (uint16_t)((t->latch & 0x00FFu) | (value << 8));
            if ((t->cr & CR_START) == 0) {
                t->counter = t->latch;
            }
        } else {
            t->latch = (uint16_t)((t->latch & 0xFF00u) | value);
        }
        break;
    }
    case CIA_SDR:
        c->sdr = value;
        if ((c->ta.cr & CRA_SPOUT) != 0) {
            if (c->shift_count == 0) {
                c->shifter = value;
                c->shift_count = SHIFT_EDGES;
            } else {
                c->sdr_pending = true;
            }
        }
        break;
    case CIA_ICR:
        if ((value & CIA_INT_IRQ) != 0) {
            c->mask |= (uint8_t)(value & 0x1Fu);
        } else {
            c->mask &= (uint8_t)~value;
        }
        raise(c, 0, now);
        break;
    case CIA_CRA:
        if (((value ^ c->ta.cr) & CRA_SPOUT) != 0) {
            c->shift_count = 0;
            c->sdr_pending = false;
            c->bits_in = 0;
        }
        write_control(&c->ta, value, (value & CRA_CNT) == 0);
        break;
    case CIA_CRB:
        write_control(&c->tb, value, (value & CRB_MODE) == 0);
        break;
    default:
        write_tod(c, reg - CIA_TOD10, value, now);
        break;
    }
}

/* ---- Pins ------------------------------------------------------------------------ */

void cia_set_cnt(Cia *c, bool high, EmuTime now)
{
    bool rise = high && !c->cnt;
    cia_sync(c, now);
    c->cnt = high;
    if (!rise) {
        return;
    }
    if ((c->ta.cr & (CR_START | CRA_CNT)) == (CR_START | CRA_CNT)) {
        c->ta.delay |= COUNT1;
    }
    if ((c->tb.cr & CR_START) != 0 && (c->tb.cr & CRB_MODE) == CRB_CNT) {
        c->tb.delay |= COUNT1;
    }
}

void cia_shift_in(Cia *c, bool bit, EmuTime now)
{
    cia_sync(c, now);
    if ((c->ta.cr & CRA_SPOUT) != 0) {
        return;
    }
    c->shifter = (uint8_t)((c->shifter << 1) | (bit ? 1u : 0u));
    if (++c->bits_in == 8u) {
        c->bits_in = 0;
        c->sdr = c->shifter;
        raise(c, CIA_INT_SP, now);
    }
}

void cia_flag(Cia *c, EmuTime now)
{
    cia_sync(c, now);
    raise(c, CIA_INT_FLAG, now);
}
