/*
 * ui/widgets/UIScrollBar.h - Vertical or horizontal scroll bar (spec §4.3).
 *
 * The value runs from minimum to maximum; `page` is how much the owner
 * shows at once (it sizes the thumb and is the page step). Mouse: arrows
 * step by the step (default 1; a view scrolled in units steps by a line),
 * the track pages, the thumb drags, the wheel steps three times.
 * Holding the button on an arrow or the track repeats the step (after
 * UITimer::REPEAT_DELAY_MS, then every REPEAT_INTERVAL_MS) while the
 * pointer stays on that part; paging stops when the thumb reaches the
 * pointer. Changes made by the user send UI_NOTIFY_CHANGED; setValue does
 * not.
 *
 * Scroll bars do not take the focus: their owner (a list, an editor)
 * scrolls from the keyboard and keeps the bar in step.
 */
#ifndef UI_WIDGETS_SCROLL_BAR_H
#define UI_WIDGETS_SCROLL_BAR_H

#include "ui/UILook.h"
#include "ui/UITimer.h"

class UIScrollBar : public UIWidget, private UITimerClient {
public:
    explicit UIScrollBar(UIOrientation orientation);

    void setRange(int minimum, int maximum, int page);
    /* What an arrow moves (default 1). */
    void setStep(int step) { _step = CORE_MAX(step, 1); }
    void setValue(int value);
    int  value() const { return _value; }
    int  minimum() const { return _min; }
    int  maximum() const { return _max; }
    int  page() const { return _page; }

    /* Changes the value as the user would (notifies). */
    void scrollBy(int delta);

    /* Scroll amount of a wheel movement (dy > 0: away from the user, which
     * scrolls back), shared by everything that scrolls with the wheel; and of
     * a sideways one (dx > 0: right, which scrolls forward). */
    static int wheelDelta(float wheel);
    static int wheelDeltaAcross(float dx) { return -wheelDelta(dx); }

    /* The color the bar lies on, its owner's (default SCROLLBAR_BG): a
     * look whose bars have no track of their own shows it. */
    void setBackground(UIRole role) { _background = role; }

    /* What lies at a position along the bar (for tests and owners). */
    UIScrollPart partAt(int along) const;

    virtual void   paint(UIPaintContext &ctx);
    virtual UISize preferredSize() const;
    virtual bool   onMouse(const UIMouseEvent &e);

    /* The auto-repeat timer (tests fire it). */
    UITimer &repeatTimer() { return _repeat; }

private:
    UIOrientation _orientation;
    int           _min, _max, _page, _value, _step;
    UIScrollPart  _pressed;
    UIRole        _background;
    int           _dragOffset;   /* pointer offset inside the thumb */
    int           _pointer;      /* pointer position along the bar while pressed */
    bool          _pointerOn;    /* the pointer is over the bar */
    UITimer       _repeat;

    UIScrollBarView view() const;
    int  length() const;
    int  along(const UIMouseEvent &e) const;
    void userSet(int value);
    /* Steps the value as a press on `part` does. */
    void stepPart(UIScrollPart part);
    virtual void onTimer(UITimer &timer);
};

#endif /* UI_WIDGETS_SCROLL_BAR_H */
