/*
 * ui/retro/UICellSurface.h - Retro surface: character cells, cell diff and
 * glyph rasterizer (03 §5-6).
 */
#ifndef UI_RETRO_CELL_SURFACE_H
#define UI_RETRO_CELL_SURFACE_H

#include "ui/retro/UICellBuffer.h"
#include "ui/retro/UICellPainter.h"
#include "ui/UIFont.h"
#include "ui/UISurface.h"

class UICellSurface : public UISurface {
public:
    /* `font` must outlive the surface. */
    UICellSurface(const UIFont *font, int scale);

    virtual UIPainter *painter() { return &_painter; }
    virtual UISize     sizeUnits() const { return UISize(_cells.cols(), _cells.rows()); }
    virtual int unitWidth() const { return _font->cellWidth() * _scale; }
    virtual int unitHeight() const { return _font->cellHeight() * _scale; }
    virtual void resize(int widthPx, int heightPx);
    virtual void present(PlatWindow *window);

    UICellBuffer  &cells() { return _cells; }
    UICellPainter &cellPainter() { return _painter; }

    /* Statistics of the last present (for tests and the performance HUD). */
    size_t lastCellsRedrawn() const { return _lastRedrawn; }

private:
    const UIFont *_font;
    int           _scale;
    UICellBuffer  _cells;
    UICellPainter _painter;
    bool          _marginsPending;
    size_t        _lastRedrawn;
};

#endif /* UI_RETRO_CELL_SURFACE_H */
