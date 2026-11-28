/*
 * ui/UIFrameDrag.h - Moving and resizing a frame with the mouse, shared by
 * windows (UIWindow) and floating panels (UIDockGroup).
 *
 * begin() takes the frame and the pointer when the drag starts (both in
 * the parent's units) and which edges move: none (the frame moves), or
 * some of left, right and bottom (it resizes; the top edge is the title
 * or the row of tabs, which moves it). frameAt() gives the frame for the
 * pointer now, never smaller than a minimum size. The cursor shows what
 * the drag does. keepReachable() keeps a frame where its top row can
 * still be grabbed.
 */
#ifndef UI_FRAME_DRAG_H
#define UI_FRAME_DRAG_H

#include "plat/display.h"
#include "ui/UIGeometry.h"

class UIFrameDrag {
public:
    enum { EDGE_LEFT = 1, EDGE_RIGHT = 2, EDGE_BOTTOM = 4 };

    UIFrameDrag() : _active(false), _edges(0) {}

    void begin(const UIRect &frame, UIPoint pointer, unsigned edges);
    void end() { _active = false; }
    bool active() const { return _active; }
    bool moving() const { return _active && _edges == 0; }
    bool resizing() const { return _active && _edges != 0; }
    const UIRect &startFrame() const { return _frame; }

    /* The frame for the pointer at `pointer`: moved, or resized but not
     * below `min`. */
    UIRect frameAt(UIPoint pointer, UISize min) const;
    /* The cursor of this drag (or of a part that would start one). */
    PlatCursor cursor() const { return cursorFor(_edges); }
    static PlatCursor cursorFor(unsigned edges);
    /* The edges a point on a frame's border resizes: outside `client`, on
     * its left, right or bottom (0: none). */
    static unsigned edgesAt(const UIRect &frame, const UIRect &client, int x, int y);
    /* `frame` moved so that `keep` of its top row stays inside `area`. */
    static UIRect keepReachable(const UIRect &frame, const UIRect &area, UISize keep);

private:
    bool     _active;
    unsigned _edges;
    UIRect   _frame;
    UIPoint  _pointer;
};

#endif /* UI_FRAME_DRAG_H */
