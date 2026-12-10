/*
 * emu/common/emu_beeper.h - A one-bit speaker (02 §7): the Spectrum's
 * beeper (06 §2), the MSX's key click (16 §1).
 *
 * The speaker's level is the sum of its parts (a port's bits, a playing
 * tape's signal), each set by the machine at the master time it changes.
 * Each output frame is the mean level over its exact span of time, so the
 * pulse-width tricks of beeper music and speech come out as they sound;
 * the high-pass filter of emu_sound takes the steady level away. Nothing
 * is done per T-state, and nothing at all while the sound is off.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_COMMON_EMU_BEEPER_H
#define EMU_COMMON_EMU_BEEPER_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

#define EMU_BEEPER_PARTS 2

typedef struct EmuBeeper {
    EmuSound   *sound;
    int32_t     level;                    /* the speaker's level now: their sum */
    int32_t     part[EMU_BEEPER_PARTS];
    uint64_t    frame;                    /* the output frame being integrated */
    EmuTime     at;                       /* integrated up to this master time */
    int64_t     sum;                      /* level x time since the frame's start */
    EmuHighPass filter;
} EmuBeeper;

void emu_beeper_init(EmuBeeper *beeper, EmuSound *sound);

/* Part `part`'s level (of 32767) from master time `when` (now or earlier,
 * never before a change already told). */
void emu_beeper_set(EmuBeeper *beeper, EmuTime when, unsigned part, int32_t level);

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_BEEPER_H */
