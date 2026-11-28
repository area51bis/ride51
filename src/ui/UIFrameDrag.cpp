#include "ui/UIFrameDrag.h"

void UIFrameDrag::begin(const UIRect &frame, UIPoint pointer, unsigned edges)
{
    _active = true;
    _frame = frame;
    _pointer = pointer;
    _edges = edges;
}

UIRect UIFrameDrag::frameAt(UIPoint pointer, UISize min) const
{
    int dx = pointer.x - _pointer.x, dy = pointer.y - _pointer.y;
    UIRect f = _frame;
    if (_edges == 0) {
        f.x += dx;
        f.y += dy;
        return f;
    }
    if (_edges & EDGE_LEFT) {
        f.w = CORE_MAX(_frame.w - dx, min.w);
        f.x = _frame.right() - f.w;
    }
    if (_edges & EDGE_RIGHT) {
        f.w = CORE_MAX(_frame.w + dx, min.w);
    }
    if (_edges & EDGE_BOTTOM) {
        f.h = CORE_MAX(_frame.h + dy, min.h);
    }
    return f;
}

PlatCursor UIFrameDrag::cursorFor(unsigned edges)
{
    static const struct {
        unsigned   edges;
        PlatCursor cursor;
    } CURSORS[] = {
        { 0, PLAT_CURSOR_MOVE },
        { EDGE_LEFT, PLAT_CURSOR_RESIZE_H },
        { EDGE_RIGHT, PLAT_CURSOR_RESIZE_H },
        { EDGE_BOTTOM, PLAT_CURSOR_RESIZE_V },
        { EDGE_LEFT | EDGE_BOTTOM, PLAT_CURSOR_RESIZE_NESW },
        { EDGE_RIGHT | EDGE_BOTTOM, PLAT_CURSOR_RESIZE_NWSE },
    };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(CURSORS); i++) {
        if (CURSORS[i].edges == edges) {
            return CURSORS[i].cursor;
        }
    }
    return PLAT_CURSOR_ARROW;
}

unsigned UIFrameDrag::edgesAt(const UIRect &frame, const UIRect &client, int x, int y)
{
    if (!frame.contains(x, y) || client.contains(x, y) || y < client.y) {
        return 0;   /* inside, or on the top row */
    }
    if (y >= client.bottom()) {
        /* The bottom corners reach one unit further along the edge. */
        return EDGE_BOTTOM | (x <= client.x ? EDGE_LEFT : 0) |
               (x >= client.right() - 1 ? EDGE_RIGHT : 0);
    }
    return x < client.x ? EDGE_LEFT : x >= client.right() ? EDGE_RIGHT : 0;
}

UIRect UIFrameDrag::keepReachable(const UIRect &frame, const UIRect &area, UISize keep)
{
    UIRect r = frame;
    r.x = CORE_CLAMP(r.x, area.x - r.w + keep.w, area.right() - keep.w);
    r.y = CORE_CLAMP(r.y, area.y, area.bottom() - keep.h);
    return r;
}
