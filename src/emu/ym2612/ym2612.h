/*
 * emu/ym2612/ym2612.h - Yamaha's YM2612 (OPN2): the Mega Drive's FM sound
 * chip (D-149).
 *
 * Six channels of four operators (S1-S4; their registers at offsets 0, 4,
 * 8, Ch: S1, S3, S2, S4), joined by one of eight algorithms, S1 with its
 * own feedback; or channel 6 a DAC of 8 bits (2Ah, 2Bh). Two parts of
 * registers, each by an address port and a data port (port 0/1 the first:
 * channels 1-3 and the chip's 21h-2Bh; 2/3 the second: channels 4-6):
 *   22h      the LFO: on (bit 3), its rate (2-0)
 *   24h-26h  timer A (10 bits), timer B (8 bits)
 *   27h      channel 3's mode (7-6: normal, its operators' own frequencies,
 *            CSM), the timers' flags reset (5-4), enabled (3-2), running (1-0)
 *   28h      the keys: the operators (7-4: S4 S3 S2 S1), the channel (2-0)
 *   2Ah 2Bh  the DAC's sample and its switch (bit 7)
 *   30h-9Fh  each operator: detune and multiplier, total level, key scaling
 *            and attack, AM and first decay, second decay, sustain level and
 *            release, SSG-EG
 *   A0h-A6h  the frequencies (A4h-A6h latched, taken by A0h-A2h's write);
 *            A8h-AEh channel 3's operators' own (S3, S1, S2)
 *   B0h-B6h  feedback and algorithm; left, right, AMS, PMS
 *
 * Each operator: a 20-bit phase (the F-number, the block, the detune, the
 * multiplier; the LFO's vibrato), the shared log-sine and exponential ROMs
 * (emu_fm.h), an envelope of 10 bits (attack, two decays, release; the key
 * scaling; SSG-EG's repeats, inversions and holds) clocked each third
 * sample, the total level and the LFO's tremolo added. The algorithms'
 * connections as the chip makes them: S1's output reaches the others a
 * sample late, and so does one more connection in algorithms 0-3 and 5.
 * A channel's carriers summed at 9 bits (each operator's 14 bits >> 5,
 * clipped); its output through the YM2612's DAC as the chip multiplexes it:
 * the "ladder" (a step of 4 more between -1 and 0), each channel's sign
 * heard even when it is off a side.
 *
 * The timers count samples (A) and 16 samples (B); their flags in the
 * status (bits 1-0), the busy flag (bit 7) for 32 cycles after a data
 * write. CSM: timer A's overflow keys channel 3's operators on for a
 * sample.
 *
 * The chip makes a sample every 144 of its clocks (6 for each of its 24
 * operator slots); each output frame (48000 a second) is the mean of the
 * samples in it. It renders up to now before each access and at each
 * flush; while the sound is off only its timers and counters run, and
 * while every operator is silent it makes no samples.
 *
 * Sources: the YM2608's and YM2612's manuals; Nemesis's and Eke's tests
 * on the hardware (SpritesMind: the DAC's ladder, SSG-EG, the timers, the
 * busy flag); Nuke.YKT's die analysis (the detune's and the vibrato's
 * tables, the envelope's steps).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_YM2612_YM2612_H
#define EMU_YM2612_YM2612_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

#define YM2612_CHANNELS 6u
#define YM2612_SLOTS    4u       /* a channel's operators, in their registers' order */
#define YM2612_REGS     0x200u   /* the two parts' 256 each */

typedef struct Ym2612Slot {
    uint32_t phase;          /* 20 bits: 2^20 a cycle */
    uint32_t step;           /* a sample's phase step */
    uint16_t att;            /* the envelope's attenuation, 10 bits (0.09375 dB) */
    uint16_t tl;             /* the total level as `att` (TL x 8) */
    uint16_t sl;             /* the sustain level as `att` */
    uint16_t fnum;           /* its F-number (11 bits) and block: the channel's, or */
    uint8_t  block;          /* channel 3's operator's own */
    uint8_t  state;          /* the envelope's (ym2612.c) */
    uint8_t  raw[4];         /* each state's rate before the key scaling (0: none) */
    uint8_t  rate[4];        /* each state's rate, 6 bits */
    uint8_t  ks;             /* the key scaling, 0-3 */
    uint8_t  dt;             /* the detune, 3 bits */
    uint8_t  mul2;           /* the multiplier x 2 (0: 1/2) */
    uint8_t  ssg;            /* SSG-EG's 4 bits */
    bool     am;             /* the tremolo */
    bool     key;            /* keyed by 28h */
    bool     csm;            /* keyed by CSM for this sample */
    bool     inverted;       /* SSG-EG's output inverted */
} Ym2612Slot;

typedef struct Ym2612Channel {
    Ym2612Slot slot[YM2612_SLOTS];
    int32_t    s1_out[2];    /* S1's last two outputs (its feedback; the others' input) */
    int32_t    mem;          /* the connection a sample late */
    uint16_t   fnum;
    uint8_t    block;
    uint8_t    algorithm, feedback, ams, pms;
    bool       left, right;
} Ym2612Channel;

typedef struct Ym2612 {
    EmuSound     *sound;
    EmuClock      samples;   /* the chip's samples (its clock / 144) on the master clock */
    EmuTime       busy_length;
    EmuTime       busy_until;
    uint16_t      address;   /* 9 bits: the part and the register */
    uint8_t       reg[YM2612_REGS];
    Ym2612Channel ch[YM2612_CHANNELS];
    uint8_t       latch, latch3;        /* A4h-A6h's and ACh-AEh's */
    uint16_t      fnum3[3];             /* channel 3's operators' own: A8h, A9h, AAh */
    uint8_t       block3[3];
    /* the counters */
    uint32_t      eg_count;  /* the envelopes' clocks (12 bits) */
    uint8_t       eg_third;  /* samples to the envelopes' next clock: each third */
    uint8_t       lfo_count; /* 7 bits */
    uint8_t       lfo_wait;  /* samples into the LFO's step */
    uint8_t       lfo_am;    /* the tremolo now, 0-126 */
    uint8_t       lfo_pm;    /* the vibrato's step now, 5 bits */
    /* the timers: the samples their next overflows come at (UINT64_MAX: stopped) */
    uint64_t      timer_a, timer_b;
    uint8_t       status;    /* the timers' flags */
    bool          csm_on;    /* CSM's keys to let go at the next sample */
    uint8_t       dac;
    bool          dac_on;
    /* output */
    uint64_t      sample;    /* samples done */
    uint64_t      frame;     /* the output frame being summed */
    int64_t       sum[2];
    uint32_t      summed;
    EmuHighPass   filter[2];
} Ym2612;

/* The chip's clock is the machine's (`master_hz`) / `divider` (7 on the Mega Drive). */
void ym2612_init(Ym2612 *chip, EmuSound *sound, uint64_t master_hz, unsigned divider);

/* A reset (/IC) at `now`: every register 0 but the channels' left and right (on), the
 * operators silent, the timers stopped. */
void ym2612_reset(Ym2612 *chip, EmuTime now);

/* Port `port` (0-3) written at master time `when` (now). */
void ym2612_write(Ym2612 *chip, EmuTime when, unsigned port, uint8_t value);

/* The status at master time `when` (now): busy (bit 7), timer B's and A's flags (1, 0). */
uint8_t ym2612_read(Ym2612 *chip, EmuTime when);

/* Register `reg` (the part x 100h + the register) as written (the debugger, tests). */
CORE_INLINE uint8_t ym2612_reg(const Ym2612 *chip, unsigned reg)
{
    return chip->reg[reg & (YM2612_REGS - 1u)];
}

CORE_EXTERN_C_END

#endif /* EMU_YM2612_YM2612_H */
