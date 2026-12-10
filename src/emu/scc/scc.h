/*
 * emu/scc/scc.h - Konami's SCC (K051649), the sound chip of Konami's SCC
 * cartridges (16 §5).
 *
 * Five channels, each a 32-byte waveform (signed) played at clock / (32 x
 * (period + 1)), a 12-bit period, a 4-bit volume and an enable bit;
 * channels 4 and 5 share their waveform. A channel's output is its sample
 * x its volume without the low 4 bits (as measured on the chip); a period
 * of 8 or less stops the channel where it is, and writing a period starts
 * the sample's count again. Its registers, 256 bytes seen from 9800h in
 * the cartridge's slot (the address's low byte): 00h-7Fh the waveforms of
 * channels 1-4 (read back), 80h-89h the periods (low byte, then the high
 * 4 bits), 8Ah-8Eh the volumes, 8Fh the enable bits; 90h-9Fh the same
 * again; A0h-DFh nothing; E0h-FFh the deformation register (written; a
 * read sets it to FFh): bit 0 the periods' high 4 bits only, bit 1 their
 * low 8 only, bit 5 a waveform played from its start when its period is
 * written, bit 6 the waveforms rotating (channels 1-3; with bit 7 clear
 * the fourth's too), bit 7 the fourth's alone: a rotating waveform cannot
 * be written and reads moved on by one each period + 1 clocks. As
 * openMSX's SCC (the MegaROMs' chip, not the SCC+).
 *
 * Each output frame (48000 a second) is the mean of the chip's clocks in
 * it; it renders up to now before each write and at each flush, and makes
 * nothing while the sound is off.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_SCC_SCC_H
#define EMU_SCC_SCC_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

#define SCC_CHANNELS 5u
#define SCC_WAVES    4u          /* channel 5 plays channel 4's */
#define SCC_WAVE_LEN 32u

typedef struct Scc {
    EmuSound   *sound;
    EmuClock    clocks;          /* the chip's clock on the master clock */
    int8_t      wave[SCC_WAVES][SCC_WAVE_LEN];
    uint16_t    written[SCC_CHANNELS];   /* the periods as written */
    uint16_t    period[SCC_CHANNELS];    /* as the deformation register leaves them */
    uint8_t     volume[SCC_CHANNELS];
    uint8_t     enable;          /* bit n: channel n + 1 sounds */
    uint8_t     deform;          /* the deformation register */
    uint64_t    deform_clock;    /* the clock it was last set at (the rotation's start) */
    uint16_t    count[SCC_CHANNELS];   /* clocks left at this position */
    uint8_t     pos[SCC_CHANNELS];
    /* output */
    uint64_t    clock;           /* clocks done */
    uint64_t    frame;           /* the output frame being summed */
    int64_t     sum;
    uint32_t    summed;
    EmuHighPass filter;
} Scc;

/* `clock_hz` is the chip's clock (the MSX's CPU clock), `master_hz` the machine's. */
void scc_init(Scc *scc, EmuSound *sound, uint32_t clock_hz, uint64_t master_hz);
void scc_reset(Scc *scc, EmuTime now);

/* Register `reg` (the address's low byte) written, read at master time `when` (now). */
void    scc_write(Scc *scc, EmuTime when, uint8_t reg, uint8_t value);
uint8_t scc_read(Scc *scc, EmuTime when, uint8_t reg);

CORE_EXTERN_C_END

#endif /* EMU_SCC_SCC_H */
