/*
 * emu/cia/cia.h - The MOS 6526 CIA and its CMOS successor the 8521, as the
 * Commodore 64 has two of them (19 §1, D-137); the Amiga's 8520 later.
 *
 * Sixteen registers: ports A and B with their directions (0-3), timer A
 * and timer B (4-7: the counter read, the latch written), the time of day
 * (8-11: tenths, seconds, minutes, hours in BCD, bit 7 of the hours PM),
 * the serial data register (12), the interrupt control register (13) and
 * the timers' control registers (14, 15).
 *
 * Time: the chip counts φ2 cycles, `now` the cycle of an access (EmuTime
 * as the CPU's cycles). It runs lazily: an access first steps it through
 * the cycles before `now`, each as the chip's pipelines have it, and
 * skips in one go the stretches where only the counters count down.
 *
 * The timers (19 §8): a counter started at cycle n counts down from n + 2
 * (a read at n + 3 sees it one lower); stopped, it counts once more; a
 * forced load (bit 4) loads the latch the next cycle and holds the count
 * a cycle more. A counter that reaches 0 with a count to come underflows
 * there: it reloads the latch and skips the next count (so a running timer
 * of latch L underflows every L + 1 cycles, and timer B counting A's
 * underflows every L + 1 of them), sets its interrupt flag, stops if
 * one-shot, and pulses or
 * toggles PB6 (timer A) or PB7 (timer B) when they are its outputs. Timer
 * B counts φ2, the CNT pin's rises, timer A's underflows (counted the
 * next cycle), or those while CNT is high; CNT is high (pulled up) unless the
 * machine says otherwise (cia_set_cnt).
 *
 * Interrupts: a flag set in cycle k pulls /IRQ low from k + 1 on the 8521,
 * k + 2 on the 6526; reading the interrupt control register gives the
 * flags (bit 7: /IRQ low) and clears them, releasing /IRQ. The machine
 * learns when /IRQ will fall with cia_irq_at (the chip run ahead on a
 * copy), so it gives the CPU its interrupt at the cycle, ahead.
 *
 * The time of day counts the power line's 50 or 60 Hz (cia_init), a tenth
 * each five (CRA bit 7 set) or six ticks; reading the hours latches the
 * four registers until the tenths are read, writing the hours stops the
 * clock until the tenths are written; CRB bit 7 makes writes set the
 * alarm, whose match sets flag 2. The 12-hour clock: 12 written flips PM,
 * as the chip does; 11:59:59.9 counts to 12 with PM flipped.
 *
 * The serial port: in output mode (CRA bit 6) a byte written to register
 * 12 is shifted out at timer A's underflows, two a bit (CNT's fall and
 * rise); after the eighth bit flag 3 is set, and a byte written meanwhile
 * follows. In input mode the machine's device clocks the bits in
 * (cia_shift_in), the eighth setting flag 3.
 *
 * Ports: the outputs are a register's bits where its direction is 1, and
 * high (pulled up) where it is 0 (cia_port_out); a read gives the pins'
 * levels, the machine's (CiaBus.in, given what the chip drives: a key can
 * pull an output low). CiaBus.out says when a register's write changes a
 * port's outputs. PB6 and PB7 are the timers' outputs where CRA, CRB bit 1 says.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_CIA_CIA_H
#define EMU_CIA_CIA_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define CIA_REGISTERS 16u

/* The registers. */
#define CIA_PRA   0x0u
#define CIA_PRB   0x1u
#define CIA_DDRA  0x2u
#define CIA_DDRB  0x3u
#define CIA_TALO  0x4u
#define CIA_TAHI  0x5u
#define CIA_TBLO  0x6u
#define CIA_TBHI  0x7u
#define CIA_TOD10 0x8u
#define CIA_TODS  0x9u
#define CIA_TODM  0xAu
#define CIA_TODH  0xBu
#define CIA_SDR   0xCu
#define CIA_ICR   0xDu
#define CIA_CRA   0xEu
#define CIA_CRB   0xFu

/* The interrupt control register's flags. */
#define CIA_INT_TA   0x01u
#define CIA_INT_TB   0x02u
#define CIA_INT_TOD  0x04u   /* the alarm */
#define CIA_INT_SP   0x08u   /* the serial port's byte */
#define CIA_INT_FLAG 0x10u   /* the /FLAG pin's fall */
#define CIA_INT_IRQ  0x80u   /* read: /IRQ low; written: set the mask's bits (else clear) */

typedef enum CiaModel {
    CIA_6526,                /* NMOS: /IRQ a cycle later */
    CIA_8521                 /* CMOS (the 6526A's timing) */
} CiaModel;

typedef struct CiaBus {
    void *user;
    /* Port `port`'s (0 A, 1 B) lines as the machine has them, given what the chip drives
     * (`driven`: cia_port_out's); a bit 1 where nothing pulls it low. NULL: all high. */
    uint8_t (*in)(void *user, unsigned port, uint8_t driven);
    /* Port `port`'s outputs changed (a register's or a direction's write, PB6 or PB7). May be
     * NULL. */
    void (*out)(void *user, unsigned port, uint8_t driven);
} CiaBus;

typedef struct CiaTimer {
    uint16_t counter;
    uint16_t latch;
    uint8_t  cr;             /* its control register (bit 4, the strobe, never kept) */
    uint8_t  delay;          /* the pipeline (cia.c) */
    uint8_t  feed;           /* what enters it each cycle */
    bool     toggle;         /* PB6's or PB7's flip-flop in toggle mode */
    bool     pulse;          /* an underflow in the last cycle: the pulse mode's output */
} CiaTimer;

typedef struct Cia {
    CiaModel model;
    CiaBus   bus;
    EmuTime  now;            /* the cycles before it have been run */
    CiaTimer ta, tb;
    uint8_t  pr[2], ddr[2];
    uint8_t  icr;            /* the flags */
    uint8_t  mask;           /* the enabled ones */
    EmuTime  irq_at;         /* /IRQ low from here (EMU_TIME_NEVER: high) */
    bool     cnt;            /* the CNT pin */
    /* The serial port. */
    uint8_t  sdr;
    uint8_t  shifter;
    uint8_t  shift_count;    /* CNT's edges left of the byte going out (0: none) */
    bool     sdr_pending;    /* a byte written while one goes out */
    uint8_t  bits_in;        /* bits come in (input mode) */
    /* The time of day. */
    uint8_t  tod[4];         /* tenths, seconds, minutes, hours */
    uint8_t  alarm[4];
    uint8_t  latch[4];
    bool     latched;
    bool     stopped;
    uint8_t  tod_div;        /* power ticks into the tenth */
    uint32_t power_hz;
    uint64_t cycle_hz;
    uint64_t tick;           /* the power ticks before tick_at ... */
    EmuTime  tick_at;        /* ... and when the next comes */
} Cia;

/* A chip of `model`, reset at cycle 0; `cycle_hz` its φ2's frequency, `power_hz` the power
 * line's (the time of day's ticks: 50 or 60). */
void cia_init(Cia *cia, CiaModel model, const CiaBus *bus, uint64_t cycle_hz,
              uint32_t power_hz);

/* /RES at cycle `now`: registers zero, ports inputs, timers' latches FFFFh, the time of day
 * stopped at 1:00:00.0 AM. */
void cia_reset(Cia *cia, EmuTime now);

/* Register `reg` (0-15) read and written at cycle `now`. */
uint8_t cia_read(Cia *cia, unsigned reg, EmuTime now);
void    cia_write(Cia *cia, unsigned reg, uint8_t value, EmuTime now);

/* A register as a read would give it, without its effects (a debugger's). */
uint8_t cia_peek(const Cia *cia, unsigned reg, EmuTime now);

/* The chip run up to `now` (before a line it depends on changes). */
void cia_sync(Cia *cia, EmuTime now);

/* The cycle /IRQ is low from (now or past: low already), foreseen up to `horizon` with no
 * access in between; EMU_TIME_NEVER if not by then. */
EmuTime cia_irq_at(const Cia *cia, EmuTime horizon);

/* What port `port` drives: its outputs, high where it is an input. */
uint8_t cia_port_out(const Cia *cia, unsigned port);

/* The CNT pin's level at `now`; a rise counts (the timers in CNT's modes). */
void cia_set_cnt(Cia *cia, bool high, EmuTime now);

/* A bit clocked in on SP (CNT's rise, input mode): the eighth makes a byte, flag 3. */
void cia_shift_in(Cia *cia, bool bit, EmuTime now);

/* A fall of /FLAG at `now`: flag 4. */
void cia_flag(Cia *cia, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_CIA_CIA_H */
