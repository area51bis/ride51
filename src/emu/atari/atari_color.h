/*
 * emu/atari/atari_color.h - GTIA's 256 colors (22 §4, D-148).
 *
 * A color is hue << 4 | luma (0-15). The luma steps evenly from black to white; hue 0 is
 * gray, hues 1-15 a chroma of the same strength at every luma, its angle in U-V: NTSC's
 * delay line spaces the hues evenly (hue 1 a delay past the burst's gold, hue 15 back on it),
 * PAL's uses the angles of its even lines' delays (Altirra Hardware Reference Manual,
 * 6.3). There is no single right palette (each machine's pot sets it); these are nominal.
 */
#ifndef EMU_ATARI_ATARI_COLOR_H
#define EMU_ATARI_ATARI_COLOR_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define ATARI_COLORS 256u

/* The palette (0x00RRGGBB) of a PAL or NTSC GTIA. */
void atari_color_palette(bool pal, uint32_t palette[ATARI_COLORS]);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_COLOR_H */
