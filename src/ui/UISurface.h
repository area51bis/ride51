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
#include "ui/UIImage.h"
#include "ui/UIPainter.h"

class UISurface {
public:
    UISurface();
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

    /* The picture the window's GPU draws (UIImage::gpu): its pixels, given to the window at
     * the next present (they must stay valid until then), where they were last painted
     * (picturePlace: the painters tell it, UIImage::placed). */
    void    setPicture(const UIImage &image);
    UIRect *picturePlace() { return &_pictureAt; }
    /* Whether a picture waits for the present. */
    bool    picturePending() const { return _picturePending; }

protected:
    /* plat_window_present of `rects`, with the picture set since (alone if none changed). */
    void show(PlatWindow *window, const PlatRect *rects, size_t count);

private:
    UIImage _picture;
    UIRect  _pictureAt;
    bool    _picturePending;

    UISurface(const UISurface &);
    UISurface &operator=(const UISurface &);
};

#endif /* UI_SURFACE_H */
