/*
 * ui/UISurface.h - Where a UIScreen paints, and how frames reach the
 * display. The only style-specific part of the screen (03 §5):
 *   UICellSurface   retro (ui/retro/UICellSurface.h): cells, cell diff
 *   (modern)        pixels, presented by damaged rectangles
 *
 * Contract: present() shows everything painted since the previous present
 * with a single plat_window_present call (no partial frames, 03 §5).
 */
#ifndef UI_SURFACE_H
#define UI_SURFACE_H

#include "plat/display.h"
#include "ui/UIPainter.h"

class UISurface {
public:
    virtual ~UISurface();

    virtual UIPainter *painter() = 0;
    virtual UISize     sizeUnits() const = 0;
    /* Size of one unit in pixels (mouse coordinates are divided by it). */
    virtual int unitWidth() const = 0;
    virtual int unitHeight() const = 0;

    /* Adapts to a new pixel size. The contents become undefined: the screen
     * repaints everything. */
    virtual void resize(int widthPx, int heightPx) = 0;

    virtual void present(PlatWindow *window) = 0;
};

#endif /* UI_SURFACE_H */
