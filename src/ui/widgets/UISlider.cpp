#include "ui/widgets/UISlider.h"

UISlider::UISlider() : _min(0), _max(100), _value(0), _dragging(false), _grab(0)
{
    setFocusable(true);
}

void UISlider::setRange(int minimum, int maximum)
{
    _min = minimum;
    _max = CORE_MAX(maximum, minimum);
    _value = CORE_CLAMP(_value, _min, _max);
    invalidate();
}

void UISlider::setValue(int value)
{
    value = CORE_CLAMP(value, _min, _max);
    if (value != _value) {
        _value = value;
        invalidate();
    }
}

void UISlider::userSet(int value)
{
    int old = _value;
    setValue(value);
    if (_value != old) {
        notify(UI_NOTIFY_CHANGED);
    }
}

/* The thumb's travel: from half a thumb in to half a thumb before the end. */
int UISlider::thumbMiddle() const
{
    const UILook *l = look();
    int thumb = l ? l->sliderThumbWidth() : 1, travel = CORE_MAX(rect().w - thumb, 0);
    return _max > _min ? thumb / 2 + (int)((int64_t)travel * (_value - _min) / (_max - _min))
                       : thumb / 2;
}

int UISlider::valueAt(int x) const
{
    const UILook *l = look();
    int thumb = l ? l->sliderThumbWidth() : 1, travel = rect().w - thumb;
    if (travel <= 0) {
        return _min;
    }
    x = CORE_CLAMP(x - thumb / 2, 0, travel);
    return _min + (int)(((int64_t)x * (_max - _min) + travel / 2) / travel);
}

void UISlider::paint(UIPaintContext &ctx)
{
    UISliderView v;
    v.permille = _max > _min ? (int)((int64_t)(_value - _min) * 1000 / (_max - _min)) : 0;
    v.state = UILook::controlState(*this, _dragging);
    ctx.look->paintSlider(ctx, localRect(), v);
}

UISize UISlider::preferredSize() const
{
    const UILook *l = look();
    return l ? UISize(textSize(UISize(16, 1)).w * l->charWidth(), l->sliderHeight()) : size();
}

bool UISlider::onKey(const UIKeyEvent &e)
{
    /* What each key does: steps (a page's: PAGE), or an end. */
    enum { PAGE = 1000, FIRST = 2000, LAST = 2001 };
    static const struct {
        PlatScancode key;
        int          move;
    } KEYS[] = {
        { PLAT_SCANCODE_LEFT, -1 },        { PLAT_SCANCODE_DOWN, -1 },
        { PLAT_SCANCODE_RIGHT, 1 },        { PLAT_SCANCODE_UP, 1 },
        { PLAT_SCANCODE_PAGEDOWN, -PAGE }, { PLAT_SCANCODE_PAGEUP, PAGE },
        { PLAT_SCANCODE_HOME, FIRST },     { PLAT_SCANCODE_END, LAST },
    };
    size_t i;
    int page = CORE_MAX((_max - _min) / 10, 1);
    if (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT | PLAT_MOD_SUPER)) {
        return false;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(KEYS) && KEYS[i].key != e.scancode; i++) {
    }
    if (i == CORE_ARRAY_COUNT(KEYS)) {
        return false;
    }
    switch (KEYS[i].move) {
    case FIRST: userSet(_min); break;
    case LAST:  userSet(_max); break;
    case PAGE:  userSet(_value + page); break;
    case -PAGE: userSet(_value - page); break;
    default:    userSet(_value + KEYS[i].move); break;
    }
    return true;
}

bool UISlider::onMouse(const UIMouseEvent &e)
{
    const UILook *l = look();
    int half = (l ? l->sliderThumbWidth() : 1) / 2;
    switch (e.kind) {
    case UI_MOUSE_DOWN:
        if (e.button != PLAT_MOUSE_LEFT || !effectivelyEnabled()) {
            return false;
        }
        setFocus();
        _grab = e.x - thumbMiddle();
        if (_grab < -half || _grab > half) {   /* off the thumb: the thumb there */
            _grab = 0;
            userSet(valueAt(e.x));
        }
        _dragging = true;
        invalidate();
        return true;
    case UI_MOUSE_MOVE:
        if (_dragging) {
            userSet(valueAt(e.x - _grab));
        }
        return _dragging;
    case UI_MOUSE_UP:
        if (!_dragging) {
            return false;
        }
        _dragging = false;
        invalidate();
        return true;
    case UI_MOUSE_WHEEL:
        userSet(_value + (e.wheelDy > 0 ? 1 : e.wheelDy < 0 ? -1 : 0));
        return true;
    default:
        return false;
    }
}
