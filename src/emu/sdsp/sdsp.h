/*
 * emu/sdsp/sdsp.h - The Sony S-DSP, the SNES's sound generator (20 §6, D-138).
 *
 * Eight voices of BRR samples from the APU's RAM, their pitch (modulated
 * by the previous voice's output or not), the gaussian interpolation,
 * ADSR and GAIN envelopes, noise; the echo through the RAM with its FIR
 * filter and feedback; 32 000 stereo samples a second.
 *
 * The chip works through each sample in 32 steps, one an SPC700 cycle,
 * each doing its part of the voices and the echo in the real chip's order
 * (its reads of the directory, the BRR blocks and the echo buffer at
 * their step): sdsp_run takes a number of steps, so the SPC700 and the
 * DSP see each other's RAM and registers as they do on the console.
 *
 * Registers 00h-7Fh (80h-FFh read as their mirrors and not written):
 * sdsp_read and sdsp_write, as the S-SMP's DSPADDR and DSPDATA reach them.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SDSP_SDSP_H
#define EMU_SDSP_SDSP_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define SDSP_VOICES 8
#define SDSP_STEPS  32   /* steps (SPC700 cycles) a sample */

typedef void (*SdspOutput)(void *user, int16_t left, int16_t right);

typedef struct SdspVoice {
    int16_t  buffer[24];      /* 12 decoded samples, mirrored */
    unsigned index;           /* its registers' base: 00h, 10h, ... 70h */
    unsigned bit;             /* its bit in KON, KOFF, PMON, NON, EON and ENDX */
    int      volume[2];
    unsigned pitch;           /* 14 bits */
    unsigned source, adsr0, adsr1, gain, envx;
    unsigned buffer_offset;   /* where the next 4 samples are decoded (0-11) */
    unsigned interp;          /* the position between samples (1000h a sample) */
    unsigned brr_address;     /* the current BRR block's */
    unsigned brr_offset;      /* the byte decoded next in it (1-8) */
    unsigned keyon_delay;     /* KON's setup: 5 to 0 */
    unsigned mode;            /* the envelope's: release, attack, decay, sustain */
    int      envelope;        /* 0-7FFh */
    int      hidden;          /* the envelope before its rate's check (GAIN mode 7's bend) */
    bool     t_looped;
} SdspVoice;

typedef struct Sdsp {
    uint8_t  *ram;            /* the APU's 64 KB */
    uint8_t   regs[128];
    SdspVoice voice[SDSP_VOICES];
    unsigned  step;           /* in the current sample, 0-31 */
    unsigned  counter;        /* the rates' counter (7800h down) */
    unsigned  t_endx;         /* ENDX as the voices set it, copied to the register at V7 */
    unsigned  kon_latch;      /* KON's bits until taken */
    unsigned  t_kon, t_koff, t_pmon, t_non, t_eon;   /* the registers as last latched */
    uint16_t  rate_left[32];  /* samples to each rate's next event (0: this one), the
                               * counter's remainders kept without dividing; 0's never 0 */
    bool      sample_odd;     /* KON and KOFF are taken every other sample */
    bool      soft_reset, mute;
    int       main_volume[2], main_output[2];
    int       echo_feedback, echo_volume[2], fir[8];
    int16_t   history[2][8];
    unsigned  echo_page, echo_delay, history_offset;
    bool      echo_readonly;
    int       echo_input[2], echo_output[2];
    unsigned  t_echo_page, echo_address, echo_offset, echo_length;
    bool      t_echo_readonly;
    unsigned  noise_rate, lfsr;
    unsigned  dir, t_dir, t_source, t_brr_address, t_next_address, t_header, t_byte;
    unsigned  t_adsr0, t_envx, t_outx, t_pitch;
    int       t_output;
    uint64_t  samples;        /* made since power on */
    unsigned  ran;            /* in sdsp_run, the steps done before the current one */
    SdspOutput output;        /* each sample made (NULL: none) */
    void      *user;
} Sdsp;

/* Power on: registers cleared but FLG (E0h: soft reset, muted, echo not
 * written), the voices still; `ram` is the APU's. */
void sdsp_init(Sdsp *d, uint8_t *ram, SdspOutput output, void *user);

/* /RESET: FLG E0h again, the step at the sample's start. */
void sdsp_reset(Sdsp *d);

uint8_t sdsp_read(const Sdsp *d, unsigned address);
void    sdsp_write(Sdsp *d, unsigned address, uint8_t value);

/* `steps` steps of the chip (an SPC700 cycle each). */
void sdsp_run(Sdsp *d, unsigned steps);

CORE_EXTERN_C_END

#endif /* EMU_SDSP_SDSP_H */
