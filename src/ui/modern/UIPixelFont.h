/*
 * ui/modern/UIPixelFont.h - The modern style's text font: every character
 * a cell of coverage at the screen's resolution (03 §3, D-077).
 *
 * Two sources, one way of drawing: the built-in 8x16 font (each font pixel
 * a scale x scale block, fully covered or not: pixel-exact as ever), or a
 * monospaced font of the system (UIFontFace) at a size, rasterized by
 * font/ttf at size x scale pixels per em, hinted. A character the system
 * font lacks comes from the built-in font, on the same baseline, centred;
 * one neither has is the built-in replacement box.
 *
 * Metrics are units (logical pixels): the cell's width and height (all
 * characters one cell: monospaced), the baseline and the row of a hotkey's
 * underline. A cell (UIGlyphCell) is width x scale by height x scale
 * coverage bytes, with the extent of each row's ink.
 *
 * Each character is rasterized the first time it is drawn and kept; the
 * code points below U+2800 (what the built-in font covers) have a slot of
 * their own, so drawing one needs no search. Others draw the replacement.
 *
 * Ownership: borrows the bitmap font and the face, which must outlive it.
 * Thread-safety: UI thread only (the cache fills while drawing).
 */
#ifndef UI_MODERN_PIXEL_FONT_H
#define UI_MODERN_PIXEL_FONT_H

#include "core/arena.h"
#include "ui/UIFont.h"

class UIFontFace;

/* A character's cell at the screen's resolution: its coverage, and where each row's ink is,
 * so drawing it skips the blank rows and margins. */
struct UIGlyphCell {
    const uint8_t *cover;   /* width x height bytes, 0 to 255, a row after another */
    const uint8_t *ink;     /* per row: its first column with ink and the one after its
                             * last (the same: none) */
};

/* A character cell, in units. */
struct UIFontMetrics {
    int width, height;
    int baseline;    /* rows from the top to the baseline */
    int underline;   /* the row a hotkey's underline is drawn on */
};

class UIPixelFont {
public:
    /* Sizes of a system font, in units per em. */
    enum { DEFAULT_SIZE = 13, MIN_SIZE = 8, MAX_SIZE = 32 };

    /* The built-in 8x16 font. */
    UIPixelFont(const UIFont *bitmap, int scale);
    /* `face` at `size` (clamped to MIN_SIZE..MAX_SIZE) units per em. */
    UIPixelFont(const UIFont *bitmap, UIFontFace *face, int size, int scale);
    ~UIPixelFont();

    /* The built-in font's cell. */
    static UIFontMetrics builtinMetrics();

    const UIFontMetrics &metrics() const { return _metrics; }
    int                  scale() const { return _scale; }
    bool                 system() const { return _face != NULL; }

    /* `cp`'s cell: metrics().width * scale() by metrics().height * scale(). */
    const UIGlyphCell *glyph(uint32_t cp) const
    {
        return cp < TABLE_SIZE && _glyphs[cp] ? _glyphs[cp] : make(cp);
    }
    /* How many cells were rasterized (the cache's misses; tests). */
    int rasterized() const { return _rasterized; }

private:
    enum { TABLE_SIZE = 0x2800 };

    const UIFont               *_bitmap;
    UIFontFace                 *_face;
    int                         _size;
    int                         _scale;
    UIFontMetrics               _metrics;
    mutable const UIGlyphCell **_glyphs;   /* TABLE_SIZE slots */
    mutable const UIGlyphCell  *_replacement;
    mutable CoreArena           _arena;
    mutable int                 _rasterized;

    void               init();
    const UIGlyphCell *make(uint32_t cp) const;
    /* A blank coverage of a cell, in the cache; keep() makes the cell of it once it is
     * drawn (finding its rows' ink). */
    uint8_t           *newCover() const;
    const UIGlyphCell *keep(const uint8_t *cover) const;
    /* `cp`'s built-in glyph (or the replacement box) into a cell's coverage. */
    void               drawBitmap(uint32_t cp, uint8_t *cover) const;

    UIPixelFont(const UIPixelFont &);
    UIPixelFont &operator=(const UIPixelFont &);
};

#endif /* UI_MODERN_PIXEL_FONT_H */
