/*
 * emu/c64/c64_color.h - The VIC-II's 16 colors (19 §4).
 *
 * Philip Timmermann's ("Pepto") palette, measured from a 6569's signal:
 * the color indices of the picture to 0x00RRGGBB.
 */
#ifndef EMU_C64_C64_COLOR_H
#define EMU_C64_C64_COLOR_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define C64_COLORS 16u

extern const uint32_t C64_PALETTE[C64_COLORS];

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_COLOR_H */
