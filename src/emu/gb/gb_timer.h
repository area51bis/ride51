/*
 * emu/gb/gb_timer.h - The Game Boy's timer: DIV and TIMA (23 §2, D-147).
 *
 * The SoC's system counter counts the CPU's clock (4 a machine cycle);
 * DIV is its bits 8-15. TIMA counts the falling edges of one of its bits
 * (TAC: bit 9, 3, 5 or 7, ANDed with TAC's enable), so a write to DIV (the
 * counter cleared) or to TAC can make an edge. When TIMA overflows it
 * reads 00h for a machine cycle; then TMA is loaded and the timer's
 * interrupt raised. A write to TIMA in that cycle cancels both; in the
 * next, when TMA is loaded, a write to TIMA is lost and one to TMA goes
 * to TIMA too.
 *
 * Lazy: nothing runs per cycle. The counter is computed from the time
 * since it was last cleared; TIMA is brought up to each access and each
 * question, edge by edge (an overflow at most each 16 dots); the next
 * reload's time is told ahead (gb_timer_irq_at) for the CPU's IF.
 *
 * Time is EmuTime's dots; `rate` counts a dot (1, 2 in double speed).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_GB_GB_TIMER_H
#define EMU_GB_GB_TIMER_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

typedef struct GbTimer {
    uint64_t counts;        /* the counter at `counts_at` (since its last clearing) */
    EmuTime  counts_at;
    unsigned rate;          /* counts a dot */
    EmuTime  synced;        /* TIMA is of this time */
    EmuTime  reload_at;     /* the overflow's reload and interrupt (EMU_TIME_NEVER) */
    EmuTime  reloaded_at;   /* the last reload: its machine cycle takes TMA's writes */
    uint16_t tima;
    uint8_t  tma, tac;
} GbTimer;

/* Power on: the counter `counter` at `now` (the boot's), TIMA, TMA, TAC zero. */
void gb_timer_power_on(GbTimer *timer, uint16_t counter, unsigned rate, EmuTime now);

/* The counter at `now`, all its bits (the serial port's clock is one). */
uint64_t gb_timer_counter(const GbTimer *timer, EmuTime now);

/* When the counter reaches `counts` (the first dot it is there). */
EmuTime gb_timer_when(const GbTimer *timer, uint64_t counts);

/* The `k`th fall of the counter's bit `bit` after `after` (1: the next): the serial
 * port's clock too. */
EmuTime gb_timer_fall(const GbTimer *timer, EmuTime after, unsigned bit, uint64_t k);

/* The registers at `now`: FF04h-FF07h by their offset (0-3). */
uint8_t gb_timer_read(GbTimer *timer, unsigned reg, EmuTime now);
void    gb_timer_write(GbTimer *timer, unsigned reg, uint8_t value, EmuTime now);

/* The next reload's time (its interrupt) after `now` if nothing is written, or
 * EMU_TIME_NEVER. */
EmuTime gb_timer_irq_at(GbTimer *timer, EmuTime now);

/* The rate changed at `now` (the Color's speed switch). */
void gb_timer_set_rate(GbTimer *timer, unsigned rate, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_TIMER_H */
