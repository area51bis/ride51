/*
 * ui/modern/UIPixelSurface.h - Modern surface: a buffer of physical pixels
 * that the modern look paints, presented by the regions painted (03 §5).
 *
 * One unit is one logical pixel; the buffer holds `scale` physical pixels
 * per unit in each direction. The screen paints its damaged regions bottom
 * to top into the buffer; present() copies exactly those regions to the
 * window's framebuffer and shows them with one present call (no partial
 * frames). The buffer, not the window, keeps the pixels, so headless runs
 * (tests) paint the same way.
 *
 * Ownership: owns its buffer; does not own the font.
 */
#ifndef UI_MODERN_PIXEL_SURFACE_H
#define UI_MODERN_PIXEL_SURFACE_H

#include "ui/modern/UIPixelPainter.h"
#include "ui/UISurface.h"

class UIPixelSurface : public UISurface {
public:
    /* `font` must outlive the surface; its scale is the surface's. */
    explicit UIPixelSurface(const UIPixelFont *font);
    virtual ~UIPixelSurface();

    virtual UIPainter *painter() { return &_painter; }
    virtual UISize     sizeUnits() const { return UISize(_unitsW, _unitsH); }
    virtual int unitWidth() const { return _scale; }
    virtual int unitHeight() const { return _scale; }
    virtual void resize(int widthPx, int heightPx);
    virtual void present(PlatWindow *window);

    UIPixelPainter &pixelPainter() { return _painter; }
    /* The buffer: width x height physical pixels, 0x00RRGGBB. */
    const uint32_t *pixels() const { return _pixels; }
    int width() const { return _unitsW * _scale; }
    int height() const { return _unitsH * _scale; }

private:
    const UIPixelFont *_font;
    int                _scale;
    int            _unitsW, _unitsH;
    uint32_t      *_pixels;
    UIPixelPainter _painter;
    bool           _marginsPending;   /* clear what lies beyond whole units */

    UIPixelSurface(const UIPixelSurface &);
    UIPixelSurface &operator=(const UIPixelSurface &);
};

#endif /* UI_MODERN_PIXEL_SURFACE_H */
