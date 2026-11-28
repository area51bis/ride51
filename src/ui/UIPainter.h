/*
 * ui/UIPainter.h - Drawing interface used by widgets and looks (03 §1, §5).
 *
 * Coordinates are in units, relative to the current origin. The window
 * manager pushes a frame (origin + clip) for each widget before painting it,
 * so a widget always paints at (0, 0) of its own area and never outside it.
 *
 * The base class holds what both styles share (frames, solid fills, text).
 * Each style's painter adds its own primitives (cells for retro, pixels for
 * modern), and only that style's look uses them (paired by construction:
 * kind() is checked in debug builds).
 */
#ifndef UI_PAINTER_H
#define UI_PAINTER_H

#include "core/assert.h"
#include "ui/UIGeometry.h"
#include "ui/UIImage.h"

enum UIPainterKind {
    UI_PAINTER_CELLS,
    UI_PAINTER_PIXELS
};

class UIPainter {
public:
    explicit UIPainter(UIPainterKind kind);
    virtual ~UIPainter();

    UIPainterKind kind() const { return _kind; }

    /* Enters a child area: `area` is in the current coordinates. The new
     * origin is its top-left corner, and the clip shrinks to it. */
    void pushFrame(const UIRect &area);
    void popFrame();

    /* Current clip, in current (local) coordinates. */
    UIRect clip() const;

    /* Resets the frame stack to the whole surface with the given clip (one
     * damaged region; a painter may note it to present it later). */
    virtual void begin(const UIRect &surfaceClip);

    /* Fills a rectangle with a solid colour (character cells become spaces). */
    virtual void fillRect(const UIRect &r, UIColor color) = 0;

    /* Draws UTF-8 text starting at (x, y) with the given colours. One unit
     * per character in retro; the modern painter advances by its font
     * width. Returns the x coordinate after the last character. */
    virtual int drawText(int x, int y, const char *utf8, size_t len, UIColor fg,
                         UIColor bg) = 0;

    /* Fills `area` with `image` scaled to fit it with its shape, black
     * around it (UIImage). In pixels in both styles: the retro style draws
     * it over the cells it covers when the frame is presented, the only
     * thing besides shadows that is not drawn with characters (D-051). */
    virtual void drawImage(const UIRect &area, const UIImage &image) = 0;

protected:
    struct Frame {
        int    originX, originY;   /* absolute */
        UIRect clip;                 /* absolute */
    };

    const Frame &top() const { return _frames[_depth]; }

    /* Converts a local rectangle to absolute coordinates, clipped. */
    UIRect toAbsoluteClipped(const UIRect &r) const;
    UIRect toAbsolute(const UIRect &r) const
    {
        return r.translated(top().originX, top().originY);
    }

private:
    enum { MAX_DEPTH = 64 };

    UIPainterKind _kind;
    Frame         _frames[MAX_DEPTH];
    int           _depth;
};

#endif /* UI_PAINTER_H */
