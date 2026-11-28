/*
 * ui/modern/UIPixelPainter.h - Painter for the modern style: pixels with
 * antialiased rounded shapes, alpha blending and soft shadows (03 §5).
 *
 * Coordinates are units (logical pixels) like every painter; the target is
 * in physical pixels, `scale` per unit, so rounded corners and shadows are
 * computed at the physical resolution and stay smooth on HiDPI screens.
 * Text is the modern font's (UIPixelFont): each character a cell of
 * coverage at the physical resolution, blended in the text's colour.
 *
 * Shapes are antialiased only where they need it (corners and circles):
 * straight edges fall on whole pixels. Every primitive clips to the
 * current frame, so a shape cut by the clip paints the same pixels as the
 * part of the whole shape inside it (incremental = full repaint).
 *
 * Ownership: does not own the target pixels or the font.
 */
#ifndef UI_MODERN_PIXEL_PAINTER_H
#define UI_MODERN_PIXEL_PAINTER_H

#include "ui/UIDamage.h"
#include "ui/UIPainter.h"
#include "ui/modern/UIPixelFont.h"

/* A monochrome image of at most 16 columns: a row a word, a bit a pixel (bit 15: the left
 * column; 1 = ink). */
struct UIMask {
    uint8_t         width;
    uint8_t         height;
    const uint16_t *rows;
};

class UIPixelPainter : public UIPainter {
public:
    UIPixelPainter();

    /* Where to paint: `pixels` holds width x height physical pixels, at
     * the font's scale. */
    void setTarget(uint32_t *pixels, int width, int height, int stride, const UIPixelFont *font);
    int  scale() const { return _scale; }
    /* The cell of the font text is drawn with. */
    const UIFontMetrics &fontMetrics() const { return _font->metrics(); }

    /* Opaque rectangle. */
    virtual void fillRect(const UIRect &r, UIColor color);
    /* Text on an opaque background (one font cell per character). */
    virtual int  drawText(int x, int y, const char *utf8, size_t len, UIColor fg, UIColor bg);

    /* Text over what is already painted; at most `maxChars` characters.
     * Returns the x after the text. */
    int  drawTextOver(int x, int y, const char *utf8, size_t len, UIColor fg,
                      int maxChars = 0x7FFFFFFF);
    void drawGlyphOver(int x, int y, uint32_t cp, UIColor fg);

    virtual void drawImage(const UIRect &area, const UIImage &image);

    /* Mixes `color` into a rectangle; alpha 0 (nothing) to 255 (opaque). */
    void blendRect(const UIRect &r, UIColor color, int alpha);

    /* A rectangle with rounded corners (radius in units, limited to half
     * the shorter side), filled or as an outline `width` units thick. A
     * radius of half the side gives a circle. */
    void fillRounded(const UIRect &r, int radius, UIColor color, int alpha = 255);
    void strokeRounded(const UIRect &r, int radius, int width, UIColor color, int alpha = 255);

    /* The drop shadow of the rounded rectangle `caster`: the same shape
     * moved `offset` units right and down, `alpha` inside it and fading
     * out over `blur` units around it. What the caster covers is left
     * alone (it paints over it next). */
    void shadow(const UIRect &caster, int radius, int offset, int blur, UIColor color,
                int alpha);

    /* A small monochrome image (UIMask): its set bits in `color`, the others transparent;
     * one unit per pixel. */
    void drawMask(int x, int y, const UIMask &mask, UIColor color);

    /* The unit rectangles painted since the last call (one per begin()):
     * what present() must show. */
    UIDamage &painted() { return _painted; }

    virtual void begin(const UIRect &surfaceClip);

private:
    uint32_t     *_pixels;
    int           _width, _height, _stride;
    int           _scale;
    const UIPixelFont *_font;
    UIDamage           _painted;

    /* Physical clip of the current frame, and a local unit rectangle in
     * physical pixels (not clipped). */
    void physClip(int *x0, int *y0, int *x1, int *y1) const;
    void toPhys(const UIRect &r, int *x0, int *y0, int *x1, int *y1) const;

    /* Rows [ry0, ry1) of the opaque rounded box [x0, x1) x [y0, y1). */
    void paintCornerRows(int x0, int y0, int x1, int y1, int rad, int ry0, int ry1,
                         UIColor color);
    /* Paints coverage(px, py) * alpha of `color` over the physical box. */
    void paintRoundedRing(int ox0, int oy0, int ox1, int oy1, int orad, int ix0, int iy0,
                          int ix1, int iy1, int irad, UIColor color, int alpha);
};

#endif /* UI_MODERN_PIXEL_PAINTER_H */
