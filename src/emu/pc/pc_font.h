/*
 * emu/pc/pc_font.h - The PC's character shapes: code page 437 in the
 * project's bitmap fonts (D-005, D-078: data/fonts, loaded before the
 * machine by app_fonts_load), for the video BIOS's fonts and the CGA's
 * character generator, as a VGA BIOS has them: each size drawn as such.
 */
#ifndef EMU_PC_PC_FONT_H
#define EMU_PC_PC_FONT_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* Character `ch` (code page 437) in `height` scan lines (8, 14 or 16: the
 * font of that size), a byte each, bit 7 the leftmost dot. Character 0 is
 * blank. */
void pc_font_glyph(unsigned ch, unsigned height, uint8_t *rows);

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_FONT_H */
