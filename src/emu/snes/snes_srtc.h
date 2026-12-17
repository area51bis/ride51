/*
 * emu/snes/snes_srtc.h - Sharp's S-RTC (20 §9, D-138).
 *
 * The clock of its HiROM boards: 2800h read, 2801h written, a nibble at a time (as ares:
 * 0Dh to read, 0Eh for a command, 0 to write the 12 digits, 4 to clear), the year from 1000
 * by three digits, the weekday worked out when the date is written. It counts the seconds
 * of emulated time from a start the front end gives (the host's local time: the core never
 * reads the host's clock); kept with its moment on the host (snes_srtc_save).
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_SRTC_H
#define EMU_SNES_SNES_SRTC_H

#include "emu/common/emu_sched.h"

CORE_EXTERN_C_BEGIN

#define SNES_SRTC_SAVE 16u   /* the digits (8 bytes), the host's seconds then (8) */

typedef struct SnesSrtc {
    unsigned second, minute, hour, day, month, year, weekday;   /* year from 1000 */
    int      state;          /* ready, command, read, write */
    int      index;          /* the digit; -1 before the first */
    uint64_t master_hz;
    EmuTime  last;           /* the last whole second counted */
} SnesSrtc;

void snes_srtc_init(SnesSrtc *r, uint64_t master_hz);

/* Its time `local` (seconds since 1970, local) at master time `now`. */
void snes_srtc_set(SnesSrtc *r, int64_t local, EmuTime now);

/* Power on or /RESET at `now`: reading, the time kept. */
void snes_srtc_reset(SnesSrtc *r, EmuTime now);

/* 2800h (`reg` 0) read, 2801h (1) written, at `now`. */
uint8_t snes_srtc_read(SnesSrtc *r, unsigned reg, uint8_t bus, EmuTime now);
void    snes_srtc_write(SnesSrtc *r, unsigned reg, uint8_t value, EmuTime now);

/* Kept at host time `host` (local seconds), and taken back at host time `host`: run on by
 * the time between (none when that is negative). */
void snes_srtc_save(SnesSrtc *r, uint8_t out[SNES_SRTC_SAVE], int64_t host, EmuTime now);
void snes_srtc_load(SnesSrtc *r, const uint8_t in[SNES_SRTC_SAVE], int64_t host, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_SRTC_H */
