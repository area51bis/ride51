/*
 * emu/sn76489/sn76489.h - Texas Instruments' SN76489 sound chip, as the
 * Master System has it (17 §1, D-099), and the TI original of the SG-1000
 * and the ColecoVision (17 §9): the two differ in the noise's shift
 * register only, a variant as data.
 *
 * Three tone channels and a noise channel, written through one port:
 * - a byte with bit 7 set latches a register (bits 6-5 the channel, bit 4
 *   volume or tone/noise) and writes its low 4 bits; a byte with bit 7
 *   clear writes the latched register's high bits: a tone's period's upper
 *   6, a volume's 4, the noise's 3;
 * - the generators step at clock / 16; a tone's 10-bit counter counts down
 *   and reloads its period, its output flipping each time; a period of 0
 *   or 1 holds the output high (what games play samples through, with the
 *   volume);
 * - the noise's counter reloads 16, 32, 64 or channel 3's period (its
 *   rate, bits 1-0); its shift register moves each second reload, its bit 0
 *   the output; bit 2 white noise (the feedback the taps' parity) or
 *   periodic (bit 0 fed back); writing the noise's register sets the
 *   register to its top bit alone;
 * - the volumes: 2 dB a step, 0 the loudest, 15 silent.
 * Sources: SMS Power's SN76489 page (Maxim's measurements: the shift
 * registers, the taps, the periods 0 and 1, the volume table).
 *
 * The Game Gear's stereo (its port 06h, sn_set_stereo): each channel to
 * the left (bits 7-4, the noise's the top), the right (bits 3-0), both or
 * neither; FFh at power on, the other machines' every channel to both.
 *
 * Each output frame (48000 a second) is the mean of the chip's steps in
 * it, rendered in spans between the outputs' changes; it renders up to now
 * before each write and at each flush, and makes nothing while the sound
 * is off (nor while silent).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_SN76489_SN76489_H
#define EMU_SN76489_SN76489_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

#define SN_CHANNELS 4u           /* three tones and the noise */
#define SN_NOISE    3u

/* The noise's shift register by chip. */
typedef enum SnVariant {
    SN_SEGA,                     /* 16 bits, white taps 0 and 3 (Master System, Game Gear) */
    SN_TI,                       /* 15 bits, white taps 0 and 1 (SG-1000, ColecoVision) */
    SN_VARIANT_COUNT
} SnVariant;

typedef struct Sn76489 {
    EmuSound   *sound;
    EmuClock    steps;           /* the generators' steps (clock / 16) on the master clock */
    uint8_t     variant;         /* SnVariant */
    uint8_t     latched;         /* the register bits 7-4 of the last latch chose (0-7) */
    uint16_t    tone[3];         /* the periods, 10 bits */
    uint8_t     noise;           /* the noise's register, 3 bits */
    uint8_t     volume[SN_CHANNELS];
    /* generators */
    uint16_t    count[SN_CHANNELS];   /* steps to the next reload */
    uint8_t     out[SN_CHANNELS];     /* the outputs, 0 or 1 (the noise's: the register's bit 0) */
    uint8_t     noise_phase;     /* the noise's counter's flip-flop: shifts as it rises */
    uint16_t    lfsr;
    uint8_t     stereo;          /* the channels each side hears (sn_set_stereo) */
    /* output */
    uint64_t    step;            /* steps done */
    uint64_t    frame;           /* the output frame being summed */
    int64_t     sum[2];          /* left, right */
    uint32_t    summed;
    bool        muted;           /* runs, heard not (sn_set_muted) */
    EmuHighPass filter[2];
} Sn76489;

/* The chip's clock is the machine's (`master_hz`) / `divider`: 1 on the Master System (the
 * CPU's), 15 on the Mega Drive. */
void sn_init(Sn76489 *sn, SnVariant variant, EmuSound *sound, uint64_t master_hz,
             unsigned divider);

/* Power on at `now`: every volume 15 (silent), the periods and the noise 0. */
void sn_reset(Sn76489 *sn, EmuTime now);

/* The chip's output cut off or let through from master time `when` (now): the Japanese
 * Master System's audio control (port F2h). */
void sn_set_muted(Sn76489 *sn, EmuTime when, bool muted);

/* The Game Gear's stereo register (06h) written at master time `when` (now): bits 7-4 the
 * channels heard on the left (bit 4 tone 0, bit 7 the noise), bits 3-0 on the right. */
void sn_set_stereo(Sn76489 *sn, EmuTime when, uint8_t value);

/* The port written at master time `when` (now). */
void sn_write(Sn76489 *sn, EmuTime when, uint8_t value);

/* A register as the debugger shows it: 0, 2, 4 the tones' periods, 6 the
 * noise, 1, 3, 5, 7 the volumes (the latch's numbering). */
unsigned sn_reg(const Sn76489 *sn, unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_SN76489_SN76489_H */
