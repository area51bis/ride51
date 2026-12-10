/*
 * emu/ay/ay.h - The AY-3-8912 sound chip of the 128K (06 §1, D-060), and
 * Yamaha's YM2149 (the Sunsoft 5B's, D-111).
 *
 * Our own implementation of the chip as it works:
 * - three tone generators (12-bit periods: a square wave of clock / (16 x
 *   period); period 0 is 1), a noise generator (5-bit period, a 17-bit
 *   shift register), an envelope generator (16-bit period, 16 steps of
 *   clock / 16 x period each, the 16 shapes of register 13, restarted by
 *   each write to it);
 * - the mixer (register 7: a channel sounds when its tone and its noise,
 *   each unless disabled, are both high) and the volumes (4 bits or the
 *   envelope), on the chip's logarithmic scale;
 * - registers read back as the chip keeps them (unused bits 0); the I/O
 *   port A (register 14) reads what was written when it is an output, and
 *   FFh when it is an input: the chip's side (ay_port_a), which the
 *   machine ANDs with what the 128K's sockets drive (zx_serial).
 * The generators step at clock / 8 (221675 times a second on the 128K);
 * each output frame (48000 a second) is the mean of the steps in it. It
 * renders up to now before each register write and at each flush; while
 * the sound is off it makes nothing and costs nothing (the generators
 * wait, as nobody hears them).
 *
 * The YM2149 (ay_set_chip) is the same chip but for its envelope and
 * volumes: the envelope has 32 steps, each half as long (a ramp takes as
 * long), its levels 1.5 dB apart (the two lowest silent); a volume v is
 * the envelope's level 2v + 1. Its clock is given as an AY's would be
 * (the YM2149 with SEL low, as the 5B has it, divides its clock by 2).
 *
 * Output: mono (the three channels on both sides), or stereo ABC (A left,
 * B centre, C right) or ACB. Chips that share the output (Turbo Sound's
 * two) each give their part: half as loud each, as the board's mixer
 * does, so that both together fit as one does.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_AY_AY_H
#define EMU_AY_AY_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

typedef enum AyStereo {
    AY_MONO,
    AY_ABC,
    AY_ACB,
    AY_STEREO_COUNT
} AyStereo;

typedef enum AyChip {
    AY_CHIP_AY,          /* the AY-3-8910/8912 */
    AY_CHIP_YM2149,
    AY_CHIP_COUNT
} AyChip;

typedef struct Ay {
    EmuSound   *sound;
    EmuClock    steps;           /* the generators' steps (clock / 8) on the master clock */
    uint8_t     regs[16];
    uint8_t     selected;        /* the register port FFFDh chose */
    AyStereo    stereo;
    AyChip      chip;
    uint8_t     share;           /* chips sharing the output: the level divided by it */
    /* generators */
    uint16_t    tone_count[3];
    uint8_t     tone_out[3];     /* 0 or 1 */
    uint16_t    noise_count;
    uint32_t    noise_lfsr;
    uint8_t     noise_out;
    uint32_t    env_count;
    uint8_t     env_step;        /* 0-15 (0-31 on the YM2149) of the current ramp */
    bool        env_holding;
    bool        env_attack;      /* the ramp goes up */
    uint8_t     prescale;        /* noise and envelope step every second step */
    /* output */
    uint64_t    step;            /* steps done (master time's count) */
    uint64_t    frame;           /* the output frame being summed */
    int64_t     sum[2];
    uint32_t    summed;          /* steps in the sums */
    EmuHighPass filter[2];
} Ay;

/* `clock_hz` is the chip's clock, `master_hz` the machine's; `share`,
 * the chips sharing the output (1, or 2 with Turbo Sound). */
void ay_init(Ay *ay, EmuSound *sound, uint32_t clock_hz, uint64_t master_hz,
             unsigned share);
void ay_reset(Ay *ay, EmuTime now);

/* Port FFFDh written (the register to use), FFFDh read, BFFDh written:
 * at master time `when` (now). */
void    ay_select(Ay *ay, uint8_t value);
uint8_t ay_read(const Ay *ay);
void    ay_write(Ay *ay, EmuTime when, uint8_t value);

#define AY_PORT_A 14      /* the register of the I/O port A */
#define AY_MIXER  7       /* its bit 6: port A is an output */

/* Port A's pins as the chip drives them: the register while it is an
 * output, FFh (nothing pulled low) while it is an input. */
uint8_t ay_port_a(const Ay *ay);

/* A register as it reads (for snapshots and the debugger), and set as a
 * snapshot has it (the envelope restarts if it is register 13). */
uint8_t ay_reg(const Ay *ay, unsigned index);
void    ay_set_reg(Ay *ay, EmuTime when, unsigned index, uint8_t value);

void ay_set_stereo(Ay *ay, EmuTime when, AyStereo stereo);

/* Which chip it is (an AY after ay_init); its envelope restarts. */
void ay_set_chip(Ay *ay, EmuTime when, AyChip chip);

/* The stereo modes' names ("mono", "abc", "acb"), and the mode of a name. */
const char *ay_stereo_name(AyStereo stereo);
bool        ay_stereo_of(const char *name, AyStereo *stereo);

CORE_EXTERN_C_END

#endif /* EMU_AY_AY_H */
