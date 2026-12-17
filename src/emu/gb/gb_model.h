/*
 * emu/gb/gb_model.h - The Game Boy's models as data (23 §3, D-147).
 *
 * A model says the state its boot ROM leaves at 0100h, where the machine
 * starts without one (23 §7): the CPU's registers, the system counter
 * (DIV's bits and those below), the PPU's place in its frame, IF, P1's
 * rows; the Color's for its own cartridges and for the monochrome ones
 * (its DMG mode), with the palettes and the wave RAM its boot leaves. The
 * LCD's four shades (the monochrome models); its boot ROM's size and SHA-1
 * (MAME's dump), for a user's. The machine reads the row; no branch per
 * model.
 *
 * Thread-safety: constant data.
 */
#ifndef EMU_GB_GB_MODEL_H
#define EMU_GB_GB_MODEL_H

#include "emu/gb/gb_ppu.h"

CORE_EXTERN_C_BEGIN

/* The state a boot ROM leaves at 0100h. */
typedef struct GbStart {
    uint16_t af, bc, de, hl;      /* SP FFFEh */
    uint16_t counter;             /* the system counter */
    uint32_t position;            /* the PPU's dot in its frame */
    uint8_t  iflags;              /* IF */
    uint8_t  select;              /* P1's row bits (4-5) */
    uint8_t  cps[2];              /* the Color's BCPS and OCPS */
    const uint8_t *palettes;      /* the Color's: BG's, then OBJ's (2 x 64); NULL: none */
} GbStart;

typedef struct GbModel {
    const char    *id;            /* "dmg", for --machine */
    const char    *name;          /* "Game Boy" */
    bool           cgb;           /* a Color: its banks, palettes, speeds */
    GbStart        start;         /* at 0100h: a monochrome model's, the Color's own cartridges' */
    GbStart        dmg_start;     /* the Color's, with a monochrome cartridge (its DMG mode) */
    const uint8_t *wave;          /* the wave RAM the boot leaves (16 bytes), or NULL: zero */
    uint32_t       shades[4];     /* a monochrome LCD's shades, lightest first (0xRRGGBB) */
    uint16_t       boot_size;     /* its boot ROM: 256 bytes, the Color's 2304 */
    const char    *boot_sha1;
} GbModel;

extern const GbModel gb_model_dmg;
extern const GbModel gb_model_mgb;
extern const GbModel gb_model_cgb;

/* The model of an id (case-insensitive), or NULL; the models in order (NULL past the last). */
const GbModel *gb_model_find(const char *id);
const GbModel *gb_model_at(unsigned index);

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_MODEL_H */
