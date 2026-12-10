/*
 * emu/zx/zx_beeper.c - The beeper (see zx_beeper.h).
 */
#include "emu/zx/zx_beeper.h"

#include <string.h>

#define EAR_LEVEL 8000   /* of 32767: room for the AY and the tape */
#define MIC_LEVEL 700
#define TAPE_LEVEL 5000

/* The speaker's parts. */
#define PART_PORT 0u
#define PART_TAPE 1u

void zx_beeper_init(ZxBeeper *beeper, EmuSound *sound)
{
    memset(beeper, 0, sizeof *beeper);
    emu_beeper_init(&beeper->speaker, sound);
}

void zx_beeper_set(ZxBeeper *beeper, EmuTime when, uint8_t port_fe)
{
    bool ear = (port_fe & 0x10u) != 0, mic = (port_fe & 0x08u) != 0;
    beeper->port_level = beeper->ear_xor_mic ? ((ear != mic) ? EAR_LEVEL : 0)
                                             : (ear ? EAR_LEVEL : 0) + (mic ? MIC_LEVEL : 0);
    emu_beeper_set(&beeper->speaker, when, PART_PORT, beeper->port_level);
}

void zx_beeper_set_tape(ZxBeeper *beeper, EmuTime when, bool high)
{
    emu_beeper_set(&beeper->speaker, when, PART_TAPE, high ? TAPE_LEVEL : 0);
}
