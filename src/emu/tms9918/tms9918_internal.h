/*
 * emu/tms9918/tms9918_internal.h - What tms9918.c shares with
 * tms9918_mode4.c, tms9918_v99.c and tms9918_cmd.c: the line's geometry, a
 * pattern byte's pixels, the tables' addresses, VRAM's writes and slots;
 * the Sega chips' mode 4 (17 §4), the V9938's bitmap modes, sprites mode 2
 * and command engine (16 §12).
 */
#ifndef EMU_TMS9918_TMS9918_INTERNAL_H
#define EMU_TMS9918_TMS9918_INTERNAL_H

#include "emu/tms9918/tms9918.h"

#define TMS_GFX_ACTIVE_COL 13u     /* picture columns before the active area */
#define TMS_MODE4_INDEX    0x1Fu   /* a mode 4 line's byte: its CRAM index */
#define TMS_PLANAR_BANK    0x10000u /* graphics 6 and 7: the odd addresses' bank */

#define TMS_BYTES_1  0x0101010101010101ull
#define TMS_BYTES_7F 0x7F7F7F7F7F7F7F7Full
#define TMS_BYTES_80 0x8080808080808080ull

/* A pattern byte's eight pixels, a byte each (0 or 1, the leftmost first): bit 7 first, or
 * bit 0 first when flipped. Eight pixels drawn at once (as little-endian 64 bits). */
CORE_INLINE uint64_t tms_expand(uint64_t b, bool flip)
{
    uint64_t x = (b * TMS_BYTES_1) & (flip ? 0x8040201008040201ull : 0x0102040810204080ull);
    return ((x + TMS_BYTES_7F) >> 7) & TMS_BYTES_1;
}

/* A table's address as the chips make it (openMSX's VRAMWindow): the base's bits from `low`
 * up ANDed with the index's below `bits` (graphics 2's and text 2's masks). */
CORE_INLINE unsigned tms_masked(unsigned base, unsigned low, unsigned bits, unsigned index)
{
    return (base | ((1u << low) - 1u)) & (index | ~((1u << bits) - 1u));
}

/* The sprite tables' bases (the V9938's R11 the attributes' high bits; R6 wider). */
CORE_INLINE unsigned tms_attribute_base(const Tms9918 *t)
{
    return ((unsigned)t->reg[11] << 15 | (unsigned)t->reg[5] << 7) & t->vram_mask;
}

CORE_INLINE unsigned tms_sprite_pattern_base(const Tms9918 *t)
{
    return ((unsigned)t->reg[6] << 11) & t->vram_mask;
}

/* The V9938's VRAM address in graphics 6 and 7 of `address` as the CPU and the tables see it:
 * the even ones in the first 64 KB, the odd ones in the second. */
CORE_INLINE uint32_t tms_planar(uint32_t address)
{
    return ((address << 16) | (address >> 1)) & 0x1FFFFu;
}

/* A sprite table's byte at `address` (interleaved in graphics 6 and 7). */
CORE_INLINE uint8_t tms_sprite_byte(const Tms9918 *t, unsigned address)
{
    return t->vram[t->planar ? tms_planar(address) : address];
}

/* Whether the chip shows mode 4 now. */
CORE_INLINE bool tms_mode4(const Tms9918 *t)
{
    return t->chip->sega && (t->reg[0] & TMS_R0_M4);
}

/* The backdrop's color: R7's low 4 bits (the sprite palette's in mode 4). */
CORE_INLINE uint8_t tms_backdrop(const Tms9918 *t)
{
    return (uint8_t)((t->reg[7] & 0x0Fu) | (tms_mode4(t) ? 0x10u : 0u));
}

/* Active line `y` in mode 4 (the display on) into `p` (its 256 pixels: CRAM indices, bit 7
 * set where the background is in front of sprites: TMS_MODE4_INDEX masks it off), `hit`
 * marking the columns where two sprites' opaque pixels meet; the sprites evaluated unless
 * `evaluated`. Records the pattern rows and name rows the line reads. */
void tms_mode4_line(Tms9918 *t, unsigned y, bool evaluated, uint8_t *p, uint8_t *hit);

/* The sprites on active line `y` evaluated, as the chip does as the line starts (the V
 * counter's step), the display on or off: the ninth's flag set. */
void tms_mode4_evaluate(Tms9918 *t, unsigned y);

/* A border line's sprites (its V counter `v`, the display on): not shown, their collisions
 * marked in `hit` (the 315-5124's, FluBBa's VDP test); no overflow. */
void tms_mode4_border(Tms9918 *t, unsigned v, uint8_t *hit);

/* Whether VRAM byte `address` is one a mode 4 line built reads. */
bool tms_mode4_reads(const Tms9918 *t, unsigned address);

/* How a V9938 line holds its pixels: a palette index a pixel, a half pixel (text 2, graphics
 * 6), graphics 5's half pixels of 2 bits, graphics 7's colors (GGGRRRBB). */
typedef enum TmsForm { TMS_FORM_PIXELS, TMS_FORM_HALVES, TMS_FORM_G5, TMS_FORM_G7 } TmsForm;

/* The V9938's bitmap modes' active line `y` (0-255, scrolled) into `p` (TmsForm's). */
void tms_line_g4(const Tms9918 *t, unsigned y, uint8_t *p);
void tms_line_g5(const Tms9918 *t, unsigned y, uint8_t *p);
void tms_line_g6(const Tms9918 *t, unsigned y, uint8_t *p);
void tms_line_g7(const Tms9918 *t, unsigned y, uint8_t *p);

/* Whether logical VRAM byte `address` is one of bitmap line `y`'s. */
bool tms_bitmap_reads(const Tms9918 *t, unsigned y, uint32_t address);

/* Sprites mode 2 (t->sprites, evaluated on line `y`) over active line `p` held in `form`,
 * `hit` marking (of the 256) the columns where two that collide meet. */
void tms_sprites2(const Tms9918 *t, unsigned y, TmsForm form, uint8_t *p, uint8_t *hit);

/* The V9938's command engine (tms9918_cmd.c): reset; R32 + `index` written at the chip's time
 * (`drawn`); its access at `cmd_at` made (the picture drawn to it); stopped when the mode is
 * no bitmap one; the slot at `at` (its next access, or one before) the CPU's; S2's bits (2),
 * S7-S9 read. */
#define TMS_CMD_WAITING UINT64_MAX

void    tms_cmd_reset(Tms9918 *t);
void    tms_cmd_register(Tms9918 *t, unsigned index, uint8_t value);
void    tms_cmd_step(Tms9918 *t);
void    tms_cmd_mode_changed(Tms9918 *t);
void    tms_cmd_steal(Tms9918 *t, uint64_t at);
uint8_t tms_cmd_status(Tms9918 *t, unsigned n);

/* The first CPU (and command) access slot at or after tick `at`. */
uint64_t tms_next_slot(const Tms9918 *t, uint64_t at);

/* The command engine's next slot: the first at least `delta` memory cycles after tick `at`
 * (the sprites' cycle added; openMSX's command deltas). */
uint64_t tms_cmd_slot(const Tms9918 *t, uint64_t at, unsigned delta);

/* VRAM byte `index` (as kept: graphics 6 and 7 interleaved) written; the line built again if
 * it reads it. */
void tms_store(Tms9918 *t, uint32_t index, uint8_t value);

#endif /* EMU_TMS9918_TMS9918_INTERNAL_H */
