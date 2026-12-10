#include "ui/UIFont.h"

#include "app/dirs.h"
#include "core/assert.h"
#include "font/faces.h"

#include <string.h>

/* Largest supported scale; a glyph row then spans 8 * MAX_SCALE pixels. */
static const int MAX_SCALE = 16;

UIFont::UIFont()
{
    uint32_t cp;

    CoreError err;
    if (app_fonts_load(&err) != CORE_STATUS_OK) {   /* the programs' own file (D-078) */
        core_panic("%s", err.message);
    }
    memset(_present, 0, sizeof _present);
    font_face_glyph(FONT_8X16, 0xFFFFFFFFu, _replacement);   /* any missing code point */
    for (cp = 0; cp < TABLE_SIZE; cp++) {
        if (font_face_glyph(FONT_8X16, cp, _rows[cp])) {
            _present[cp >> 3] = (uint8_t)(_present[cp >> 3] | (1u << (cp & 7u)));
        }
    }
}

bool UIFont::hasGlyph(uint32_t cp) const
{
    return cp < TABLE_SIZE && (_present[cp >> 3] & (1u << (cp & 7u))) != 0;
}

const uint8_t *UIFont::glyph(uint32_t cp) const
{
    return hasGlyph(cp) ? _rows[cp] : _replacement;
}

void UIFont::draw(const PlatFramebuffer &fb, int x, int y, int scale, uint32_t cp, UIColor fg,
                  UIColor bg) const
{
    drawRows(fb, x, y, scale, glyph(cp), fg, bg);
}

void UIFont::drawRows(const PlatFramebuffer &fb, int x, int y, int scale, const uint8_t *rows,
                      UIColor fg, UIColor bg)
{
    const int width = 8 * scale;
    uint32_t run[8 * MAX_SCALE];
    int x0, x1, row;

    CORE_ASSERT(scale >= 1 && scale <= MAX_SCALE);
    x0 = CORE_MAX(x, 0);
    x1 = CORE_MIN(x + width, fb.width);
    if (x1 <= x0) {
        return;
    }
    for (row = 0; row < 16; row++) {
        uint8_t bits = rows[row];
        int col, s, py;

        /* Expand one glyph row into a pixel run once, then copy it to the
         * `scale` framebuffer rows it covers. */
        for (col = 0; col < 8; col++) {
            UIColor c = (bits & (0x80u >> col)) ? fg : bg;
            for (s = 0; s < scale; s++) {
                run[col * scale + s] = c;
            }
        }
        for (s = 0; s < scale; s++) {
            py = y + row * scale + s;
            if (py < 0 || py >= fb.height) {
                continue;
            }
            memcpy(fb.pixels + (size_t)py * (size_t)fb.stride + x0, run + (x0 - x),
                   (size_t)(x1 - x0) * sizeof(uint32_t));
        }
    }
}
