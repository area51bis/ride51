/*
 * emu/pc/pc_font.c - Code page 437 from the project's bitmap fonts.
 */
#include "emu/pc/pc_font.h"

#include "core/textcodec.h"
#include "font/faces.h"

#include <string.h>

void pc_font_glyph(unsigned ch, unsigned height, uint8_t *rows)
{
    FontFace face = height == FONT_8X8_HEIGHT    ? FONT_8X8
                    : height == FONT_8X14_HEIGHT ? FONT_8X14
                                                 : FONT_8X16;
    if ((ch & 0xFF) == 0) {
        memset(rows, 0, (size_t)font_face_height(face));
        return;
    }
    font_face_glyph(face, core_cp437_picture((uint8_t)ch), rows);
}
