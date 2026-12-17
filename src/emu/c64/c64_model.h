/*
 * emu/c64/c64_model.h - The C64's models as data (19 §3, D-137).
 *
 * A model is its VIC-II (lines, cycles), its CPU clock, its CIAs, its
 * power line (the time of day's ticks) and the time its 6510's port keeps
 * the charge of bits 6 and 7 once they are inputs. The firmware is the
 * user's (19 §7): the good dumps' SHA-1s, MAME's, as app_rom_find takes
 * them.
 */
#ifndef EMU_C64_C64_MODEL_H
#define EMU_C64_C64_MODEL_H

#include "emu/c64/c64_vic.h"
#include "emu/cia/cia.h"
#include "emu/sid/sid.h"

CORE_EXTERN_C_BEGIN

#define C64_BASIC_SIZE   0x2000u
#define C64_KERNAL_SIZE  0x2000u
#define C64_CHARGEN_SIZE 0x1000u

/* The firmware's good dumps: BASIC V2 (901226-01), the KERNAL (901227-03), the characters
 * (901225-01). */
extern const char C64_BASIC_SHA1S[];
extern const char C64_KERNAL_SHA1S[];
extern const char C64_CHARGEN_SHA1S[];

typedef struct C64Model {
    const char       *id;          /* "pal", for --machine */
    const char       *name;        /* "C64 (PAL)" */
    uint32_t          cpu_hz;      /* φ2: EmuTime's ticks a second */
    uint32_t          power_hz;    /* the mains: the time of day's ticks */
    const C64VicChip *vic;
    CiaModel          cia;
    SidModel          sid;
    uint32_t          port_fade;   /* cycles the port's bits 6-7 keep a 1 as inputs */
} C64Model;

extern const C64Model c64_model_pal;
extern const C64Model c64_model_ntsc;
extern const C64Model c64_model_c64c;

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const C64Model *c64_model_find(const char *id);
const C64Model *c64_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_MODEL_H */
