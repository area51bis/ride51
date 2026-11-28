/*
 * ui/UIPressTracker.h - Mouse press tracking shared by clickable controls.
 *
 * A control is drawn pressed while the left button, pressed on it, is held
 * with the pointer inside; releasing inside fires it. Moving out and back in
 * before releasing behaves like the classic buttons.
 */
#ifndef UI_PRESS_TRACKER_H
#define UI_PRESS_TRACKER_H

#include "ui/UIWidget.h"

class UIPressTracker {
public:
    enum Result {
        IGNORED,   /* not a press of ours: let it bubble */
        HANDLED,   /* consumed, nothing to do */
        FIRED      /* released inside: the control acts now */
    };

    UIPressTracker() : _tracking(false), _inside(false) {}

    /* Whether to draw the control pressed. */
    bool pressed() const { return _tracking && _inside; }

    /* Feeds a mouse event of `w`; invalidates `w` when its look changes. */
    Result handle(UIWidget &w, const UIMouseEvent &e);

private:
    bool _tracking;
    bool _inside;
};

#endif /* UI_PRESS_TRACKER_H */
