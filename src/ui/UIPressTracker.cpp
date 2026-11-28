#include "ui/UIPressTracker.h"

UIPressTracker::Result UIPressTracker::handle(UIWidget &w, const UIMouseEvent &e)
{
    switch (e.kind) {
    case UI_MOUSE_DOWN:
        if (e.button != PLAT_MOUSE_LEFT) {
            return IGNORED;
        }
        _tracking = true;
        _inside = true;
        w.invalidate();
        return HANDLED;
    case UI_MOUSE_MOVE:
        if (!_tracking) {
            return IGNORED;
        }
        if (_inside != w.localRect().contains(e.x, e.y)) {
            _inside = !_inside;
            w.invalidate();
        }
        return HANDLED;
    case UI_MOUSE_UP: {
        bool fire = _tracking && _inside;
        if (!_tracking) {
            return IGNORED;
        }
        _tracking = false;
        _inside = false;
        w.invalidate();
        return fire ? FIRED : HANDLED;
    }
    default:
        return IGNORED;
    }
}
