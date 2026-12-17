/*
 * emu/gb/gb_timer.c - The timer (see gb_timer.h).
 */
#include "emu/gb/gb_timer.h"

#define TAC_ENABLE 0x04u
#define DIV  0u
#define TIMA 1u
#define TMA  2u
#define TAC  3u

/* The counter's bit TIMA counts the falls of, by TAC's low bits. */
static const uint8_t TAC_BIT[4] = { 9, 3, 5, 7 };

/* A machine cycle: 4 counts. */
static EmuTime cycle(const GbTimer *t)
{
    return 4u / t->rate;
}

uint64_t gb_timer_counter(const GbTimer *t, EmuTime now)
{
    return t->counts + (now - t->counts_at) * t->rate;
}

EmuTime gb_timer_when(const GbTimer *t, uint64_t counts)
{
    return t->counts_at + (counts - t->counts + t->rate - 1u) / t->rate;
}

/* The bit TIMA follows, as it is at `now` (enable ANDed). */
static bool signal(const GbTimer *t, EmuTime now)
{
    return (t->tac & TAC_ENABLE) && (gb_timer_counter(t, now) >> TAC_BIT[t->tac & 3u] & 1u);
}

EmuTime gb_timer_fall(const GbTimer *t, EmuTime after, unsigned bit, uint64_t k)
{
    uint64_t period = (uint64_t)2u << bit;
    return gb_timer_when(t, (gb_timer_counter(t, after) / period + k) * period);
}

/* The `k`th fall TIMA counts after `after` (1: the next), or EMU_TIME_NEVER while
 * disabled. */
static EmuTime fall_after(const GbTimer *t, EmuTime after, uint64_t k)
{
    return (t->tac & TAC_ENABLE) ? gb_timer_fall(t, after, TAC_BIT[t->tac & 3u], k)
                                 : EMU_TIME_NEVER;
}

static void increment(GbTimer *t, EmuTime at)
{
    if (++t->tima == 0x100u) {
        t->tima = 0;
        t->reload_at = at + cycle(t);
    }
}

/* TIMA brought up to `now`: its reload, then each fall. */
static void run_to(GbTimer *t, EmuTime now)
{
    for (;;) {
        EmuTime fall = fall_after(t, t->synced, 1);
        if (t->reload_at <= now && t->reload_at <= fall) {
            t->tima = t->tma;
            t->reloaded_at = t->reload_at;
            t->reload_at = EMU_TIME_NEVER;
        }
        if (fall > now) {
            break;
        }
        t->synced = fall;
        increment(t, fall);
    }
    t->synced = now;
}

/* In the machine cycle that loads TMA. */
static bool reloading(const GbTimer *t, EmuTime now)
{
    return t->reloaded_at != EMU_TIME_NEVER && now >= t->reloaded_at &&
           now < t->reloaded_at + cycle(t);
}

void gb_timer_power_on(GbTimer *t, uint16_t counter, unsigned rate, EmuTime now)
{
    t->counts = counter;
    t->counts_at = now;
    t->rate = rate;
    t->synced = now;
    t->reload_at = EMU_TIME_NEVER;
    t->reloaded_at = EMU_TIME_NEVER;
    t->tima = 0;
    t->tma = 0;
    t->tac = 0;
}

uint8_t gb_timer_read(GbTimer *t, unsigned reg, EmuTime now)
{
    switch (reg) {
    case DIV: return (uint8_t)(gb_timer_counter(t, now) >> 8);
    case TIMA: run_to(t, now); return (uint8_t)t->tima;
    case TMA: return t->tma;
    default: return (uint8_t)(0xF8u | t->tac);
    }
}

void gb_timer_write(GbTimer *t, unsigned reg, uint8_t value, EmuTime now)
{
    bool before;
    run_to(t, now);
    switch (reg) {
    case DIV:
        if (signal(t, now)) {                    /* the counter cleared: its bit falls */
            increment(t, now);
        }
        t->counts = 0;
        t->counts_at = now;
        break;
    case TIMA:
        if (t->reload_at != EMU_TIME_NEVER) {    /* the overflow's cycle: no reload */
            t->reload_at = EMU_TIME_NEVER;
            t->tima = value;
        } else if (!reloading(t, now)) {
            t->tima = value;
        }
        break;
    case TMA:
        t->tma = value;
        if (reloading(t, now)) {
            t->tima = value;
        }
        break;
    default:
        before = signal(t, now);
        t->tac = (uint8_t)(value & 7u);
        if (before && !signal(t, now)) {         /* the bit followed falls */
            increment(t, now);
        }
        break;
    }
}

EmuTime gb_timer_irq_at(GbTimer *t, EmuTime now)
{
    EmuTime fall;
    run_to(t, now);
    if (t->reload_at != EMU_TIME_NEVER) {
        return t->reload_at;
    }
    fall = fall_after(t, now, 0x100u - t->tima);
    return fall == EMU_TIME_NEVER ? fall : fall + cycle(t);
}

void gb_timer_set_rate(GbTimer *t, unsigned rate, EmuTime now)
{
    run_to(t, now);
    t->counts = gb_timer_counter(t, now);
    t->counts_at = now;
    t->rate = rate;
}
