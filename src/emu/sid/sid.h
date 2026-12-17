/*
 * emu/sid/sid.h - MOS Technology's SID, the 6581 and the 8580, the C64's
 * sound (19 §9, D-137); the two as data (sid.c's CHIPS).
 *
 * Three voices, a filter and the volume, written through 29 registers
 * (00h-1Ch, mirrored every 32 bytes):
 * - a voice (7 registers from 00h, 07h, 0Eh): a 16-bit frequency added
 *   each cycle to a 24-bit accumulator; a 12-bit pulse width; its control
 *   (gate, sync, ring modulation, test, and the waveforms triangle,
 *   sawtooth, pulse and noise, several at once); attack and decay,
 *   sustain and release;
 * - the waveforms (12 bits): the sawtooth the accumulator's top bits, the
 *   triangle its bits 22-11 folded by bit 23 (ring modulation: by the
 *   source's too), the pulse high while the top 12 bits are at or over the
 *   width (a cycle late), the noise eight bits of a 23-bit shift register
 *   shifted in two phases after bit 19 rises (taps 22 and 17); several at
 *   once pull each other's bits down (sid_analog's model of real chips),
 *   the noise's register then written back; the 6581's sawtooth combined
 *   holds bit 23 down while its output's top bit is 0;
 * - the test bit holds the accumulator at 0, and in time fills the shift
 *   register with ones, bit by bit; a waveform of none keeps the last
 *   output, then fades it bit by bit (the 6581's in about 55 ms, the 8580's
 *   in about a second); voice 1 is synced and ring modulated by voice 3, 2
 *   by 1, 3 by 2 (its source's bit 23 rising zeroes the accumulator);
 * - the envelope (8 bits): a 15-bit rate counter counting to its period
 *   (the rate's) and stepping the envelope there; attack up to FFh, then
 *   decay down to the sustain level, release down to 0 when the gate
 *   falls; decay and release slowed by an exponential counter (periods 1,
 *   2, 4, 8, 16, 30 below FFh, 5Dh, 36h, 1Ah, 0Eh, 06h); at 0 it stays
 *   until the gate rises; a period lowered under the counter waits for
 *   the counter to wrap (the ADSR's delay);
 * - the filter (15h-17h) and the volume (18h): sid_analog's circuits;
 * - reads: 19h-1Ah the paddles (FFh: none connected), 1Bh voice 3's
 *   waveform's top 8 bits, 1Ch its envelope, the others the bus's last
 *   write (fading).
 * Sources: the 6581's data sheet; Dag Lem's notes on the chip (reSID's
 *   documentation); the timings measured on real chips as published with
 *   libsidplayfp's reSIDfp (the shift register's reset and fades, the
 *   floating output's).
 *
 * The chip runs by the cycle, lazily: before each access and each flush, up
 * to now. While the sound is on, each cycle's output goes through the
 * filter and the board's, a cascade of integrators and combs to a cycle /
 * 8, then a windowed sinc (20 kHz) to each output frame (48000 a second);
 * while it is off only the voices run (1Bh and 1Ch still read right).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_SID_SID_H
#define EMU_SID_SID_H

#include "emu/common/emu_sound.h"
#include "emu/sid/sid_analog.h"

CORE_EXTERN_C_BEGIN

#define SID_REGISTERS     32u   /* the decoded address bits; 1Dh-1Fh unused */
#define SID_VOICES        3u

#define SID_POTX   0x19u
#define SID_POTY   0x1Au
#define SID_OSC3   0x1Bu
#define SID_ENV3   0x1Cu

typedef enum SidModel {
    SID_6581,
    SID_8580,
    SID_MODEL_COUNT
} SidModel;

typedef struct SidVoice {
    /* oscillator */
    uint32_t acc;                /* 24 bits */
    uint16_t freq, pw;
    uint8_t  control;
    bool     msb_rising;
    uint16_t pulse;              /* the pulse's output, a cycle late: FFFh or 0 */
    /* noise: the shift register (23 bits), its latch and two-phase clock */
    uint32_t noise, latch;
    uint8_t  pipeline;           /* cycles to the shift's next phase */
    bool     test_or_reset;      /* feeds a 1 into the shift */
    uint32_t noise_reset;        /* with the test bit: cycles to its next bit filled */
    uint16_t noise_out;          /* its 8 output bits as waveform bits 11-4 */
    /* output */
    uint16_t out;                /* the waveform DAC's input (12 bits) */
    uint16_t osc3;               /* what OSC3 reads (the 8580's a cycle late) */
    uint16_t tri_saw;            /* the 8580's previous triangle and sawtooth */
    uint32_t floating;           /* waveform 0: cycles to the output's next bit faded */
    /* envelope */
    uint8_t  ad, sr;
    uint8_t  env;
    uint8_t  state;              /* sid.c's ATTACK, DECAY, RELEASE */
    bool     hold_zero;
    uint16_t rate_counter, rate_period;
    uint8_t  exp_counter, exp_period;
} SidVoice;

#define SID_FIR_HALF   43u       /* the resampler's taps each side (at a cycle / 8) */
#define SID_FIR_PHASES 128u
#define SID_FIR_RING   128u

typedef struct Sid {
    EmuSound   *sound;
    EmuClock    cycles;          /* the chip's cycles on the master clock */
    uint32_t    clock_hz;
    uint8_t     model;           /* SidModel */
    const SidAnalog *analog;
    SidVoice    voice[SID_VOICES];
    uint16_t    cutoff;          /* 11 bits */
    uint8_t     res_filt, mode_vol;
    SidFilter   filter;
    /* the bus */
    uint8_t     bus;
    uint64_t    bus_until;       /* the chip's cycle the bus fades to 0 */
    /* output: a cascade of three integrators and combs to a cycle / 8, then a windowed sinc to
     * each frame */
    uint64_t    cycle;           /* the chip's cycles done */
    uint64_t    cic_int[3], cic_comb[3];
    float       ring[SID_FIR_RING];
    uint64_t    decimated;       /* samples put in the ring */
    float      *fir;             /* [SID_FIR_PHASES][2 * SID_FIR_HALF] */
    float       gain;
    uint64_t    frame;           /* the output frame next */
} Sid;

/* `clock_hz` is the chip's clock (the C64's CPU's), `master_hz` the machine's. */
void sid_init(Sid *sid, SidModel model, EmuSound *sound, uint32_t clock_hz,
              uint64_t master_hz);

void sid_fini(Sid *sid);

/* Power on at `now`: every register 0, the envelopes 0, the filter at rest. */
void sid_reset(Sid *sid, EmuTime now);

uint8_t sid_read(Sid *sid, unsigned reg, EmuTime now);
/* What a read at `now` would give, without running the chip (a copy runs). */
uint8_t sid_peek(const Sid *sid, unsigned reg, EmuTime now);
void    sid_write(Sid *sid, unsigned reg, uint8_t value, EmuTime now);

/* A voice's 12-bit waveform output as it is. */
unsigned sid_waveform(const Sid *sid, unsigned voice);

CORE_EXTERN_C_END

#endif /* EMU_SID_SID_H */
