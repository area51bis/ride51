/*
 * emu/gb/gb_model.c - The models (see gb_model.h).
 *
 * The boot's registers are Pan Docs' ("Power Up Sequence") and mooneye's
 * boot_regs tests'; the counter mooneye's boot_div tests'; the PPU's dot
 * and the Color's palettes where the boot ROMs (MAME's dumps) leave them,
 * run from power on (a monochrome cartridge of no title the Color's boot
 * knows: its palettes for the others are the boot ROM's own).
 */
#include "emu/gb/gb_model.h"

#include "core/str.h"

#define DMG_BOOT_SIZE 0x100u
#define CGB_BOOT_SIZE 0x900u

#define WHITE 0xFF, 0x7F, 0xFF, 0x7F, 0xFF, 0x7F, 0xFF, 0x7F    /* a palette of 7FFFh */
#define WHITE7 WHITE, WHITE, WHITE, WHITE, WHITE, WHITE, WHITE
#define ZERO 0, 0, 0, 0, 0, 0, 0, 0                               /* a palette of 0000h */
#define ZERO6 ZERO, ZERO, ZERO, ZERO, ZERO, ZERO

/* The Color's palettes for its own cartridges: the background's white ... */
static const uint8_t CGB_PALETTES[2 * GB_CRAM_SIZE] = {
    WHITE, WHITE7, ZERO, ZERO, ZERO6,
};

/* ... and for a monochrome one whose title its boot does not know: BGP's shades on 7FFFh,
 * 1BEFh, 6180h, 0000h, OBP0's and OBP1's on 7FFFh, 421Fh, 1CF2h, 0000h. */
static const uint8_t CGB_DMG_PALETTES[2 * GB_CRAM_SIZE] = {
    0xFF, 0x7F, 0xEF, 0x1B, 0x80, 0x61, 0x00, 0x00, WHITE7,
    0xFF, 0x7F, 0x1F, 0x42, 0xF2, 0x1C, 0x00, 0x00, 0xFF, 0x7F, 0x1F, 0x42, 0xF2, 0x1C, 0x00, 0x00,
    ZERO6,
};

/* The Color's wave RAM after its boot. */
static const uint8_t CGB_WAVE[16] = {
    0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF, 0x00, 0xFF,
};

/* id, name, a Color; AF, BC, DE, HL, the counter, the PPU's dot, IF, P1's rows, BCPS and OCPS,
 * the palettes
 * (the Color's DMG mode's after); the wave RAM; the shades; the boot ROM. */
const GbModel gb_model_dmg = {
    "dmg", "Game Boy", false,
    { 0x01B0, 0x0013, 0x00D8, 0x014D, 0xABCC, 70168, 0x01, 0x00, { 0, 0 }, NULL },
    { 0 }, NULL,
    { 0x9BBC0F, 0x8BAC0F, 0x306230, 0x0F380F },
    DMG_BOOT_SIZE, "4ed31ec6b0b175bb109c0eb5fd3d193da823339f",
};
const GbModel gb_model_mgb = {
    "mgb", "Game Boy Pocket", false,
    { 0xFFB0, 0x0013, 0x00D8, 0x014D, 0xABCC, 70168, 0x01, 0x00, { 0, 0 }, NULL },
    { 0 }, NULL,
    { 0xC4CFA1, 0x8B956D, 0x4D533C, 0x1F1F1F },
    DMG_BOOT_SIZE, "4e68f9da03c310e84c523654b9026e51f26ce7f0",
};
const GbModel gb_model_cgb = {
    "cgb", "Game Boy Color", true,
    { 0x1180, 0x0000, 0xFF56, 0x000D, 0x1EA0, 65832, 0x01, 0x00, { 0x80, 0x81 }, CGB_PALETTES },
    { 0x1180, 0x0000, 0x0008, 0x007C, 0x2678, 67844, 0x01, 0x30, { 0x88, 0x90 }, CGB_DMG_PALETTES },
    CGB_WAVE,
    { 0 },
    CGB_BOOT_SIZE, "1293d68bf9643bc4f36954c1e80e38f39864528d",
};

static const GbModel *const MODELS[] = { &gb_model_dmg, &gb_model_mgb, &gb_model_cgb };

const GbModel *gb_model_find(const char *id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODELS); i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MODELS[i]->id), core_str_from_cstr(id))) {
            return MODELS[i];
        }
    }
    return NULL;
}

const GbModel *gb_model_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(MODELS) ? MODELS[index] : NULL;
}
