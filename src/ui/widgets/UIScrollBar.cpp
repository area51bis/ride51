#include "ui/widgets/UIScrollBar.h"

#include "ui/UIScreen.h"

/* Rows or columns scrolled by one wheel notch. */
static const int WHEEL_STEP = 3;

UIScrollBar::UIScrollBar(UIOrientation orientation)
    : _orientation(orientation), _min(0), _max(0), _page(1), _value(0), _step(1),
      _pressed(UI_SCROLL_NONE), _background(UI_ROLE_SCROLLBAR_BG), _dragOffset(0), _pointer(0),
      _pointerOn(false), _repeat(this)
{
}

void UIScrollBar::setRange(int minimum, int maximum, int page)
{
    _min = minimum;
    _max = CORE_MAX(maximum, minimum);
    _page = CORE_MAX(page, 1);
    _value = CORE_CLAMP(_value, _min, _max);
    invalidate();
}

void UIScrollBar::setValue(int value)
{
    value = CORE_CLAMP(value, _min, _max);
    if (value != _value) {
        _value = value;
        invalidate();
    }
}

void UIScrollBar::userSet(int value)
{
    int old = _value;
    setValue(value);
    if (_value != old) {
        notify(UI_NOTIFY_CHANGED);
    }
}

int UIScrollBar::wheelDelta(float wheel)
{
    return wheel > 0 ? -WHEEL_STEP : wheel < 0 ? WHEEL_STEP : 0;
}

void UIScrollBar::scrollBy(int delta)
{
    userSet(_value + delta);
}

int UIScrollBar::length() const
{
    return _orientation == UI_VERTICAL ? rect().h : rect().w;
}

/* Thumb geometry: proportional to page / (range + page), at least the
 * look's minimum, positioned by the value within the track. */
UIScrollBarView UIScrollBar::view() const
{
    const UILook *l = look();
    UIScrollBarView v;
    int arrow = l ? l->scrollBarArrowLength() : 1;
    int track = length() - 2 * arrow;
    int range = _max - _min;

    v.orientation = _orientation;
    v.pressed = _pressed;
    v.enabled = effectivelyEnabled() && range > 0;
    v.background = _background;
    v.thumbPos = 0;
    v.thumbLen = 0;
    if (v.enabled && track > 0) {
        int minThumb = l ? l->scrollBarMinThumb() : 1;
        v.thumbLen = CORE_CLAMP(track * _page / (range + _page), minThumb, track);
        v.thumbPos = arrow + (track - v.thumbLen) * (_value - _min) / range;
    }
    return v;
}

UIScrollPart UIScrollBar::partAt(int along) const
{
    const UILook *l = look();
    UIScrollBarView v = view();
    int arrow = l ? l->scrollBarArrowLength() : 1;

    if (along < 0 || along >= length()) {
        return UI_SCROLL_NONE;
    }
    if (along < arrow) {
        return UI_SCROLL_BACK_ARROW;
    }
    if (along >= length() - arrow) {
        return UI_SCROLL_FWD_ARROW;
    }
    if (v.thumbLen == 0) {
        return UI_SCROLL_NONE;
    }
    if (along < v.thumbPos) {
        return UI_SCROLL_BACK_PAGE;
    }
    return along < v.thumbPos + v.thumbLen ? UI_SCROLL_THUMB : UI_SCROLL_FWD_PAGE;
}

int UIScrollBar::along(const UIMouseEvent &e) const
{
    return _orientation == UI_VERTICAL ? e.y : e.x;
}

void UIScrollBar::paint(UIPaintContext &ctx)
{
    UIScrollBarView v = view();
    ctx.look->paintScrollBar(ctx, localRect(), v);
}

UISize UIScrollBar::preferredSize() const
{
    const UILook *l = look();
    int t = l ? l->scrollBarThickness() : 1;
    return _orientation == UI_VERTICAL ? UISize(t, rect().h) : UISize(rect().w, t);
}

void UIScrollBar::stepPart(UIScrollPart part)
{
    /* Value change of each part, as a multiple of (step, page). */
    static const struct { int step, page; } DELTA[] = {
        { 0, 0 }, { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 }, { 0, 0 },   /* by UIScrollPart */
    };
    scrollBy(DELTA[part].step * _step + DELTA[part].page * _page);
}

/* Repeats the held part's step while the pointer is on that part (a page
 * press stops once the thumb has reached the pointer). */
void UIScrollBar::onTimer(UITimer &timer)
{
    UIScreen *s = screen();
    if (_pressed == UI_SCROLL_NONE || _pressed == UI_SCROLL_THUMB || !s) {
        return;
    }
    if (s->captured() != this) {   /* the press was lost (e.g. the window lost the focus) */
        _pressed = UI_SCROLL_NONE;
        invalidate();
        return;
    }
    if (_pointerOn && partAt(_pointer) == _pressed) {
        stepPart(_pressed);
    }
    timer.start(s->loop(), UITimer::REPEAT_INTERVAL_MS, false);
}

bool UIScrollBar::onMouse(const UIMouseEvent &e)
{
    switch (e.kind) {
    case UI_MOUSE_DOWN: {
        UIScrollPart part = partAt(along(e));
        UIScreen *s = screen();
        if (e.button != PLAT_MOUSE_LEFT || part == UI_SCROLL_NONE) {
            return part != UI_SCROLL_NONE;
        }
        _pressed = part;
        _pointer = along(e);
        _pointerOn = true;
        _dragOffset = _pointer - view().thumbPos;
        invalidate();
        stepPart(part);
        if (part != UI_SCROLL_THUMB && s) {
            _repeat.start(s->loop(), UITimer::REPEAT_DELAY_MS, false);
        }
        return true;
    }
    case UI_MOUSE_MOVE:
        _pointer = along(e);
        _pointerOn = localRect().contains(e.x, e.y);
        if (_pressed == UI_SCROLL_THUMB) {
            const UILook *l = look();
            UIScrollBarView v = view();
            int arrow = l ? l->scrollBarArrowLength() : 1;
            int free = length() - 2 * arrow - v.thumbLen;   /* thumb travel */
            if (free > 0) {
                int pos = along(e) - _dragOffset - arrow;
                userSet(_min + (pos * (_max - _min) + free / 2) / free);
            }
        }
        return _pressed != UI_SCROLL_NONE;
    case UI_MOUSE_UP:
        if (_pressed == UI_SCROLL_NONE) {
            return false;
        }
        _pressed = UI_SCROLL_NONE;
        _repeat.stop();
        invalidate();
        return true;
    case UI_MOUSE_WHEEL:
        scrollBy((_orientation == UI_VERTICAL ? wheelDelta(e.wheelDy)
                                              : wheelDeltaAcross(e.wheelDx)) * _step);
        return true;
    default:
        return false;
    }
}
