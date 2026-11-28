/*
 * ui/UIScroller.h - Where a view is scrolled to along one axis, in units of
 * the style, moving smoothly in looks that scroll smoothly (D-039).
 *
 * Lists, trees and text areas keep their scroll position in units, not in
 * rows or characters: logical pixels in the modern look, cells in the
 * retro one (where a unit is a row or a column, so nothing changes). A
 * move asked for with glideTo() (wheel, keys, bringing the selection or
 * the cursor into view) is animated where the look wants it
 * (UILook::smoothScrolling): the position eases towards the target every
 * FRAME_MS, so the view slides instead of jumping a line at a time. Where
 * it does not (retro), and for jumpTo() (dragging a scroll bar's thumb),
 * the position changes at once. Each change of the position shown calls
 * the client, which repaints and moves its scroll bar.
 *
 * The animation runs on the owner's screen loop only while moving; idle
 * views cost nothing. Without a loop (no screen) every move is immediate.
 *
 * Ownership: owned by its widget (a member); does not own the widget or
 * the client. Thread-safety: UI thread only.
 */
#ifndef UI_SCROLLER_H
#define UI_SCROLLER_H

#include "ui/UITimer.h"

class UIScroller;
class UIWidget;

class UIScrollerClient {
public:
    virtual ~UIScrollerClient();
    /* The position shown changed. */
    virtual void scrollerMoved(UIScroller &scroller) = 0;
};

class UIScroller : private UITimerClient {
public:
    enum { FRAME_MS = 16 };

    UIScroller(UIWidget *owner, UIScrollerClient *client);

    /* Positions run from 0 to `maximum` (content length less the view's);
     * the position and the target are clamped to it. */
    void setMaximum(int maximum);
    int  maximum() const { return _max; }

    /* The position shown, and where it is going. */
    int  position() const { return _pos; }
    int  target() const { return _target; }
    bool moving() const { return _pos != _target; }

    /* Moves at once (and ends any animation). */
    void jumpTo(int position);
    /* Moves there, smoothly where the owner's look scrolls smoothly. */
    void glideTo(int position);
    /* glideTo, from the target (several wheel notches add up). */
    void glideBy(int delta) { glideTo(_target + delta); }

    /* The animation's timer (tests fire it). */
    UITimer &timer() { return _timer; }

private:
    UIWidget         *_owner;
    UIScrollerClient *_client;
    int               _max;
    int               _pos;
    int               _target;
    UITimer           _timer;

    void show(int position);
    virtual void onTimer(UITimer &timer);

    UIScroller(const UIScroller &);
    UIScroller &operator=(const UIScroller &);
};

#endif /* UI_SCROLLER_H */
