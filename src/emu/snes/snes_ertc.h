/*
 * emu/snes/snes_ertc.h - Epson's RTC-4513 on the SPC7110's board (20 §9, D-138).
 *
 * As ares has it: 4840h the chip select, 4841h the data (a mode, an address, then the
 * nibbles read or written, each access ready again after 8 clocks of its 2.097 MHz), 4842h
 * ready; the 16 registers (the time in BCD with the chip's own carries of bad digits, 12 or 24
 * hours, hold, the calendar, the rounding of seconds, its periodic flag). It counts emulated
 * time from a start the front end gives (the host's local time: the core never reads the
 * host's clock); kept with its moment on the host (snes_ertc_save).
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_ERTC_H
#define EMU_SNES_SNES_ERTC_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define SNES_ERTC_SAVE 16u   /* the registers (8 bytes), the host's seconds then (8) */
#define SNES_ERTC_HZ   2097152u

typedef struct SnesErtc {
    EmuClock clock;          /* its 2.097 MHz on the master clock */
    EmuTime  origin;         /* its count's start */
    uint64_t done;           /* its clocks counted */
    uint32_t seconds;        /* for the minute's and hour's flags */
    uint8_t  select, state, mdr, offset;
    EmuTime  ready_at;       /* ready again (EMU_TIME_NEVER: not until an access) */
    bool     ready, holdtick;
    uint8_t  secondlo, secondhi, battery, minutelo, minutehi, resync;
    uint8_t  hourlo, hourhi, meridian, daylo, dayhi, dayram, monthlo, monthhi, monthram;
    uint8_t  yearlo, yearhi, weekday;
    uint8_t  hold, calendar, irqflag, roundseconds, irqmask, irqduty, irqperiod;
    uint8_t  pause, stop, atime, test;
} SnesErtc;

void snes_ertc_init(SnesErtc *r, uint64_t master_hz);

/* Its time `local` (seconds since 1970, local), 12 hours, the calendar on. */
void snes_ertc_set(SnesErtc *r, int64_t local);

/* Power on or /RESET at master time `now`: its interface's, the time kept. */
void snes_ertc_reset(SnesErtc *r, EmuTime now);

/* 4840h-4842h (`reg` 0-2) at `now`. */
uint8_t snes_ertc_read(SnesErtc *r, unsigned reg, uint8_t bus, EmuTime now);
void    snes_ertc_write(SnesErtc *r, unsigned reg, uint8_t value, EmuTime now);

/* Kept at host time `host` (local seconds), and taken back at host time `host`: run on by
 * the time between (none when that is negative). */
void snes_ertc_save(SnesErtc *r, uint8_t out[SNES_ERTC_SAVE], int64_t host, EmuTime now);
void snes_ertc_load(SnesErtc *r, const uint8_t in[SNES_ERTC_SAVE], int64_t host, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_ERTC_H */
