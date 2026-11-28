/*
 * emu/pc/pc_opl.h - The Yamaha YM3812 (OPL2) and YMF262 (OPL3) of an
 * AdLib or a Sound Blaster (07 §6; D-049 step 3, D-058 step 4).
 *
 * Our own implementation of the chips' synthesis, following how the chip
 * works rather than a formula per sound:
 * - channels of 2 operators; FM or additive (CNT), feedback on the first;
 * - each operator: a 19-bit phase accumulator (F-number, block, MULT,
 *   vibrato), a waveform read as a log-sine and an exponential table, an
 *   envelope of 512 steps of 0.1875 dB with the chip's rate counters
 *   (attack, decay, sustain or percussive release, KSR), total level, key
 *   scaling of the level, tremolo;
 * - rhythm mode: bass drum, snare, tom, cymbal and hi-hat made from the
 *   phases of channels 7 and 8 and a noise generator;
 * - timers 1 (80 us) and 2 (320 us) and the status register, which is how
 *   programs find the chip, and CSM mode (timer 1 keys every channel).
 *
 * The OPL2: 9 channels, 4 waveforms behind the waveform-select bit; the
 * status's low bits read 06h. The OPL3: a second array of registers
 * (ports base + 2 and + 3) for channels 9-17; while NEW (array 1's 05h,
 * bit 0) is clear it sounds as an OPL2 with 18 channels on both sides;
 * with NEW set, 8 waveforms (with the OPL3's four: the half sine at twice
 * the rate, its absolute value, the square, the logarithmic saw), each
 * channel's output to the left and the right (C0h bits 4 and 5; C and D
 * go nowhere) and the 4-operator pairs of array 1's 04h (channels 0+3,
 * 1+4, 2+5 of each array: FM-FM, AM-FM, FM-AM or AM-AM by the two
 * channels' CNT, keyed and tuned by the first); the status's low bits
 * read 00h. An OPL2 can also be panned to one side, as the SB Pro's pair
 * of chips is.
 *
 * The chips make 49716 samples a second (3.579545 MHz / 72, the OPL3's
 * 14.318 MHz / 288); they are interpolated to the mix's 48000 frames. It
 * renders up to now before each register write and at each flush; while
 * every operator is silent it only moves its counters.
 *
 * Ports (pc_opl_write's index): the address at base + 0, the data at
 * base + 1 (388h, and 2x8h on a Sound Blaster); the OPL3's array 1 at
 * base + 2 and + 3. Reading the base gives the status.
 *
 * Not modelled: the chips' need for delays between writes (writes take
 * effect at once), the YM3014's floating-point DAC and the YAC512's (the
 * output is the 16-bit sum), the test registers.
 */
#ifndef EMU_PC_PC_OPL_H
#define EMU_PC_PC_OPL_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

#define PC_OPL_CHANNELS 18   /* the OPL3's; the OPL2 has the first 9 */
#define PC_OPL_SLOTS    36
#define PC_OPL_HZ_NUM   3579545u   /* the chip's clock; a sample is 72 of them */
#define PC_OPL_CLOCKS_PER_SAMPLE 72u

typedef enum PcOplModel { PC_OPL_OPL2, PC_OPL_OPL3 } PcOplModel;

/* Where an OPL2's output goes (the OPL3 sends each channel by C0h). */
enum { PC_OPL_LEFT = 1, PC_OPL_RIGHT = 2, PC_OPL_BOTH = 3 };

typedef struct PcOplSlot {
    uint32_t phase;      /* 19 bits; the top 10 are the waveform's position */
    uint32_t step;       /* added per sample (without vibrato) */
    int32_t  out, last;  /* this output and the one before (feedback) */
    uint16_t env;        /* attenuation, 0 (loudest) to 511, in 0.1875 dB */
    uint16_t base_att;   /* total level and key scaling, in the same steps */
    uint16_t att;        /* the attenuation of the current sample */
    uint16_t fnum;       /* the channel's, for vibrato */
    uint8_t  block, mult;
    uint8_t  stage, key; /* key: bit 0 the channel, 1 rhythm, 2 CSM */
    uint8_t  ar, dr, sl, rr, ks;
    uint8_t  wave, am, vib, hold;
} PcOplSlot;

typedef struct PcOplTimer {
    uint8_t value;
    bool    running, masked, flag;
    EmuTime next, period;   /* the next overflow, and the time between them */
} PcOplTimer;

typedef struct PcOpl {
    EmuSound  *sound;
    EmuSched  *sched;
    uint64_t   master_hz;
    PcOplModel model;
    unsigned   pan;        /* an OPL2's sides (PC_OPL_*) */
    uint16_t   address;    /* bit 8: array 1 */
    uint8_t    regs[512];  /* array 1 from 100h */
    PcOplSlot  slot[PC_OPL_SLOTS];   /* channel c: slot[2c] modulator, [2c + 1] carrier */
    uint8_t    feedback[PC_OPL_CHANNELS], additive[PC_OPL_CHANNELS];
    uint8_t    sides[PC_OPL_CHANNELS];   /* PC_OPL_LEFT | PC_OPL_RIGHT */
    uint8_t    pair[PC_OPL_CHANNELS];    /* 1: first of a 4-operator pair, 2: second */
    bool       rhythm, deep_am, deep_vib, csm, csm_pulse, opl3_new;
    uint32_t   noise;
    uint64_t   sample;     /* samples made since reset: the chip's counters */
    uint64_t   done;       /* frames rendered */
    uint32_t   frac;       /* where between `a` and `b` the next frame falls */
    int32_t    a[2], b[2]; /* the last two samples, left and right */
    int32_t    gain[2];    /* the card's mixer, x 4096 */
    PcOplTimer timer[2];
    unsigned   csm_event;  /* timer 1's overflows while CSM mode is on */
} PcOpl;

void pc_opl_init(PcOpl *opl, EmuSound *sound, EmuSched *sched, uint64_t master_hz);
void pc_opl_reset(PcOpl *opl);

/* The chip this is and an OPL2's sides (the OPL2 on both after init);
 * then a reset. */
void pc_opl_set_model(PcOpl *opl, PcOplModel model, unsigned pan);

/* The volume of each side (a card's mixer), x 4096 (4096 after init). */
void pc_opl_set_gain(PcOpl *opl, const int32_t gain[2]);

/* Ports: `index` 0 (status, address), 1 (data), 2 and 3 (the OPL3's
 * array 1: address, data). */
uint8_t pc_opl_read(PcOpl *opl, unsigned index);
void    pc_opl_write(PcOpl *opl, unsigned index, uint8_t value);

/* Renders up to now. */
void pc_opl_update(PcOpl *opl);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_OPL_H */
