/*
 * ui/UIFont.h - Bitmap font rendering for the UI (03 §3).
 *
 * Wraps the 8x16 font face (src/font), loaded from data/fonts the first time
 * (app_fonts_load; a program that cannot read it stops). All glyphs below U+2800 are decoded once
 * into a direct-indexed table, so drawing a character needs no lookup or
 * decoding. Code points without a glyph draw the replacement box.
 *
 * Ownership: create once, share read-only. Thread-safety: immutable after
 * construction.
 */
#ifndef UI_FONT_H
#define UI_FONT_H

#include "plat/display.h"
#include "ui/UIGeometry.h"

class UIFont {
public:
    UIFont();

    int cellWidth() const { return 8; }
    int cellHeight() const { return 16; }

    /* Rows of the glyph for `cp` (16 bytes, bit 7 = leftmost pixel). */
    const uint8_t *glyph(uint32_t cp) const;
    bool hasGlyph(uint32_t cp) const;

    /* Draws one glyph cell at pixel (x, y), scaled by `scale`, with opaque
     * foreground and background, clipped to the framebuffer. */
    void draw(const PlatFramebuffer &fb, int x, int y, int scale, uint32_t cp, UIColor fg,
              UIColor bg) const;
    /* The same for any cell of 16 rows (an icon's, UICellBuffer). */
    static void drawRows(const PlatFramebuffer &fb, int x, int y, int scale,
                         const uint8_t *rows, UIColor fg, UIColor bg);

private:
    enum { TABLE_SIZE = 0x2800 };

    uint8_t _rows[TABLE_SIZE][16];
    uint8_t _present[TABLE_SIZE / 8];   /* bitset: glyph exists */
    uint8_t _replacement[16];

    UIFont(const UIFont &);              /* not copyable */
    UIFont &operator=(const UIFont &);
};

#endif /* UI_FONT_H */
