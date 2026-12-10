/*
 * emu/zx/zx_beeper.h - The Spectrum's beeper (06 §2, D-052 step 2).
 *
 * The speaker (emu_beeper) follows port FEh's EAR bit (4), quietly its MIC
 * bit (3), and a playing tape's signal: on the 48K the EAR socket is wired
 * to the speaker's pin, so loading is heard as it was. The machine tells
 * the beeper each change at its T-state.
 */
#ifndef EMU_ZX_ZX_BEEPER_H
#define EMU_ZX_ZX_BEEPER_H

#include "emu/common/emu_beeper.h"

CORE_EXTERN_C_BEGIN

typedef struct ZxBeeper {
    EmuBeeper   speaker;
    int32_t     port_level;  /* port FEh's part */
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
