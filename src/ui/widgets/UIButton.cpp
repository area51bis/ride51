#include "ui/widgets/UIButton.h"

#include "ui/UIScreen.h"

UIButton::UIButton(const char *label, UICommandId command, UIButtonKind kind)
    : _label(label), _command(command), _kind(kind), _icon(UI_ICON_NONE), _isDefault(false)
{
    setFocusable(true);
}

void UIButton::setLabel(const char *label)
{
    _label.set(label);
    invalidate();
}

void UIButton::setIcon(UIIcon icon)
{
    _icon = icon;
    invalidate();
}

/* An icon button's label (and its command's shortcut). */
bool UIButton::tooltipAt(int x, int y, UIString *out, UIRect *area) const
{
    UIScreen  *s = screen();
    CoreStrBuf text;
    CORE_UNUSED(x);
    CORE_UNUSED(y);
    if (_icon == UI_ICON_NONE) {
        return UIWidget::tooltipAt(x, y, out, area);
    }
    core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, _label.text().cStr());
    if (s && s->commands() && s->commands()->exists(_command) &&
        !s->commands()->shortcut(_command).empty()) {
        core_strbuf_append_cstr(&text, " (");
        UICommandTable::formatShortcut(s->commands()->shortcut(_command), &text);
        core_strbuf_append_char(&text, ')');
    }
    out->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
    *area = localRect();
    return true;
}

void UIButton::setDefault(bool isDefault)
{
    _isDefault = isDefault;
    invalidate();
}

bool UIButton::available() const
{
    UIScreen *s = screen();
    UICommandTable *table = s ? s->commands() : NULL;
    if (!effectivelyEnabled()) {
        return false;
    }
    return !table || !table->exists(_command) || table->enabled(_command);
}

void UIButton::press()
{
    if (available()) {
        notify(UI_NOTIFY_COMMAND, _command);
    }
}

UIButtonView UIButton::view() const
{
    UIButtonView v;
    v.label = &_label;
    v.icon = _kind == UI_BUTTON_TEXT ? _icon : UI_ICON_NONE;
    v.kind = _kind;
    v.state = UILook::controlState(*this, _press.pressed());
    v.state.enabled = available();
    v.isDefault = _isDefault;
    v.onDialog = onDialog();
    return v;
}

void UIButton::paint(UIPaintContext &ctx)
{
    UIButtonView v = view();
    ctx.look->paintButton(ctx, localRect(), v);
}

UISize UIButton::preferredSize() const
{
    const UILook *l = look();
    return l ? l->buttonSize(view()) : size();
}

bool UIButton::onKey(const UIKeyEvent &e)
{
    if (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT)) {
        return false;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_SPACE:
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER:
        press();
        return true;
    default:
        return false;
    }
}

bool UIButton::onMouse(const UIMouseEvent &e)
{
    switch (_press.handle(*this, e)) {
    case UIPressTracker::FIRED:
        press();
        return true;
    case UIPressTracker::HANDLED:
        return true;
    default:
        return false;
    }
}

uint32_t UIButton::hotkey() const
{
    return _label.hotkey();
}

bool UIButton::isDefaultAction() const
{
    return _isDefault;
}

void UIButton::activate()
{
    press();   /* the focus stays where it is, as in classic dialogs */
}
