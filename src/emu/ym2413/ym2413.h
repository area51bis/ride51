/*
 * emu/ym2413/ym2413.h - Yamaha's YM2413 (OPLL): the FM sound chip of
 * MSX-MUSIC and of the Japanese Master System (D-105).
 *
 * Nine channels of two operators (a modulator and a carrier), each
 * channel one of 15 instruments in the chip's ROM or the user's (registers
 * 00h-07h); or six channels and five rhythm sounds (bass drum, snare, tom,
 * cymbal, hi-hat; register 0Eh). Registers: 10h-18h the F-numbers' low
 * bits; 20h-28h the sustain, the key, the block (octave), the F-number's
 * bit 8; 30h-38h the instrument and the volume (in the rhythm mode 36h-38h
 * the rhythm sounds' volumes). Two ports: the address (0), the data (1).
 *
 * Each operator: a phase (F-number x 2^block x the multiplier; vibrato),
 * a sine or a half sine through the chip's log-sine and exponential
 * tables, an envelope (attack, decay, sustain, release; the instrument's
 * kind: held at the sustain level, or decaying on) in 0.375 dB steps with
 * the total level, the key scaling and the tremolo added; the modulator's
 * feedback, the carrier modulated by the modulator. A note struck again
 * first damps the one sounding. The rhythm sounds from the channels 6-8
 * operators' phases and a noise.
 *
 * The chip makes a sample every 72 of its clocks; each output frame
 * (48000 a second) is the mean of the samples in it. It renders up to now
 * before each write and at each flush, and makes nothing while the sound
 * is off or no operator sounds.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_YM2413_YM2413_H
#define EMU_YM2413_YM2413_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

#define YM2413_CHANNELS 9u
#define YM2413_SLOTS    18u      /* channel c's modulator 2c, its carrier 2c + 1 */
#define YM2413_REGS     0x40u

typedef struct Ym2413Slot {
    uint32_t phase;          /* 19 bits: 2^19 a cycle */
    uint32_t step;           /* a sample's phase step, without the vibrato */
    int32_t  out[2];         /* the last two outputs (the modulator's feedback) */
    int16_t  eg;             /* the envelope's attenuation in 0.1875 dB, 0-255 */
    uint16_t fnum;           /* the channel's F-number (9 bits) */
    uint8_t  block;
    uint8_t  mul2;           /* the multiplier x 2 */
    uint8_t  state;          /* the envelope's (ym2413.c) */
    uint8_t  rates[6];       /* each state's rate (4 bits; 0: none) */
    uint8_t  rks;            /* the key scaling's rate offset */
    uint8_t  shift, row;     /* the state's rate: steps every 2^shift samples, of row `row` */
    uint8_t  tll;            /* total level and key scaling, 0.375 dB */
    uint8_t  sl;             /* the sustain level, as `eg` */
    uint8_t  fb;             /* the modulator's feedback shift; 0: none */
    bool     am, pm;         /* tremolo, vibrato */
    bool     half;           /* the half sine */
    bool     key;
} Ym2413Slot;

typedef struct Ym2413 {
    EmuSound   *sound;
    EmuClock    samples;     /* the chip's samples (its clock / 72) on the master clock */
    uint8_t     address;
    uint8_t     reg[YM2413_REGS];
    Ym2413Slot  slot[YM2413_SLOTS];
    uint32_t    count;       /* samples made: the envelopes', the tremolo's, the vibrato's */
    uint32_t    noise;       /* the rhythm's noise (23 bits) */
    uint8_t     am;          /* the tremolo now, 0.375 dB */
    /* output */
    uint64_t    sample;      /* samples done */
    uint64_t    frame;       /* the output frame being summed */
    int64_t     sum;
    uint32_t    summed;
    bool        muted;       /* runs, heard not (ym2413_set_muted) */
    EmuHighPass filter;
} Ym2413;

/* `clock_hz` is the chip's clock, `master_hz` the machine's. */
void ym2413_init(Ym2413 *chip, EmuSound *sound, uint32_t clock_hz, uint64_t master_hz);
void ym2413_reset(Ym2413 *chip, EmuTime now);

/* Port `port` (0 the address, 1 the data) written at master time `when` (now). */
void ym2413_write(Ym2413 *chip, EmuTime when, unsigned port, uint8_t value);

/* The chip's output cut off or let through from master time `when` (now): the Japanese
 * Master System's audio control (port F2h). */
void ym2413_set_muted(Ym2413 *chip, EmuTime when, bool muted);

/* Register `reg` as written (the debugger, tests). */
CORE_INLINE uint8_t ym2413_reg(const Ym2413 *chip, unsigned reg)
{
    return chip->reg[reg & (YM2413_REGS - 1u)];
}

CORE_EXTERN_C_END

#endif /* EMU_YM2413_YM2413_H */
