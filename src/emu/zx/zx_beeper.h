/*
 * emu/zx/zx_beeper.h - The Spectrum's beeper (06 §2, D-052 step 2).
 *
 * The speaker follows port FEh's EAR bit (4), quietly its MIC bit (3),
 * and a playing tape's signal: on the 48K the EAR socket is wired to the
 * speaker's pin, so loading is heard as it was.
 * Each output frame is the mean level over its exact span of T-states, so
 * the pulse-width tricks of beeper music and speech come out as they
 * sound; the high-pass filter of emu_sound takes the steady level away.
 * The machine tells the beeper each change at its T-state; nothing is done
 * per T-state, and nothing at all while the sound is off.
 */
#ifndef EMU_ZX_ZX_BEEPER_H
#define EMU_ZX_ZX_BEEPER_H

#include "emu/common/emu_sound.h"

CORE_EXTERN_C_BEGIN

typedef struct ZxBeeper {
    EmuSound   *sound;
    int32_t     level;       /* the speaker's level now: */
    int32_t     port_level;  /* port FEh's part */
    int32_t     tape_level;  /* the tape's part */
    uint64_t    frame;       /* the output frame being integrated */
    EmuTime     at;          /* integrated up to this master time */
    int64_t     sum;         /* level x T-states since the frame's start */
    EmuHighPass filter;
    bool        ear_xor_mic; /* the speaker is EAR XOR MIC (the Inves's), else their sum */
} ZxBeeper;

void zx_beeper_init(ZxBeeper *beeper, EmuSound *sound);

/* Port FEh's bits 3 and 4 changed at master time `when` (now). */
void zx_beeper_set(ZxBeeper *beeper, EmuTime when, uint8_t port_fe);
/* The tape's signal changed at master time `when` (now or earlier, never
 * before a change already told). */
void zx_beeper_set_tape(ZxBeeper *beeper, EmuTime when, bool high);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_BEEPER_H */
