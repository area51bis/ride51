#include "ui/widgets/UICheckControl.h"

UICheckControl::UICheckControl(const char *label, bool radio)
    : _label(label), _radio(radio)
{
    setFocusable(true);
}

void UICheckControl::setLabel(const char *label)
{
    _label.set(label);
    invalidate();
}

UICheckView UICheckControl::view() const
{
    UICheckView v;
    v.label = &_label;
    v.check = mark();
    v.radio = _radio;
    v.state = UILook::controlState(*this, _press.pressed());
    return v;
}

void UICheckControl::paint(UIPaintContext &ctx)
{
    UICheckView v = view();
    ctx.look->paintCheck(ctx, localRect(), v);
}

UISize UICheckControl::preferredSize() const
{
    const UILook *l = look();
    return l ? l->checkSize(view()) : size();
}

bool UICheckControl::onKey(const UIKeyEvent &e)
{
    if (e.scancode == PLAT_SCANCODE_SPACE &&
        !(e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT))) {
        toggle();
        return true;
    }
    return false;
}

bool UICheckControl::onMouse(const UIMouseEvent &e)
{
    switch (_press.handle(*this, e)) {
    case UIPressTracker::FIRED:
        toggle();
        return true;
    case UIPressTracker::HANDLED:
        return true;
    default:
        return false;
    }
}

uint32_t UICheckControl::hotkey() const
{
    return _label.hotkey();
}

void UICheckControl::activate()
{
    setFocus();
    toggle();
}
