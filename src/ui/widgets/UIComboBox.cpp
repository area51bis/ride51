#include "ui/widgets/UIComboBox.h"

#include "ui/UILook.h"

UIComboBox::UIComboBox() : _selected(-1), _minimumChars(MINIMUM_CHARS)
{
    setFocusable(true);
}

void UIComboBox::setSelected(int index)
{
    if (index < -1 || index >= items().count()) {
        return;
    }
    if (index != _selected) {
        _selected = index;
        invalidate();
    }
}

const char *UIComboBox::selectedText() const
{
    return _selected >= 0 ? items().at(_selected).cStr() : "";
}

void UIComboBox::choose(int index)
{
    int old = _selected;
    if (items().count() == 0) {
        return;
    }
    setSelected(CORE_CLAMP(index, 0, items().count() - 1));
    if (_selected != old) {
        notify(UI_NOTIFY_CHANGED);
    }
}

void UIComboBox::openList()
{
    if (effectivelyEnabled()) {
        openDropDown(this, _selected);
    }
}

void UIComboBox::dropDownChosen(int index)
{
    choose(index);
}

void UIComboBox::dropDownStateChanged()
{
    if (_selected >= items().count()) {
        _selected = -1;
    }
    invalidate();
}

void UIComboBox::paint(UIPaintContext &ctx)
{
    UIRect arrow = UIDropDown::arrowRect(*ctx.look, localRect());
    UIComboView v;
    v.text = selectedText();
    v.len = _selected >= 0 ? items().at(_selected).length() : 0;
    v.state = UILook::controlState(*this, false);
    v.open = dropDownOpen();
    ctx.look->paintComboField(ctx, UIRect(0, 0, arrow.x, rect().h), v);
    ctx.look->paintComboArrow(ctx, arrow, v);
}

/* Wide enough for the longest item. */
UISize UIComboBox::preferredSize() const
{
    const UILook *l = look();
    const UIRect probe(0, 0, 1000, 1);
    int i, chars = 0, padding;
    if (!l) {
        return size();
    }
    for (i = 0; i < items().count(); i++) {
        chars = CORE_MAX(chars, (int)items().at(i).charCount());
    }
    chars = CORE_MIN(chars, (int)MAX_PREFERRED_CHARS);   /* its list shows them whole */
    padding = probe.w - l->textInputTextRect(probe).w;   /* the field's margins */
    return UISize(padding + chars * l->charWidth() + l->comboArrowWidth(), l->fieldHeight());
}

UISize UIComboBox::minimumSize() const
{
    const UILook *l = look();
    const UIRect probe(0, 0, 1000, 1);
    UISize       want = preferredSize();
    if (!l) {
        return want;
    }
    int padding = probe.w - l->textInputTextRect(probe).w;
    return UISize(CORE_MIN(padding + _minimumChars * l->charWidth() + l->comboArrowWidth(),
                           want.w),
                  want.h);
}

bool UIComboBox::onKey(const UIKeyEvent &e)
{
    if (UIDropDown::isToggleKey(e)) {
        openList();
        return true;
    }
    if (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT)) {
        return false;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_UP:
        choose(_selected - 1);
        return true;
    case PLAT_SCANCODE_DOWN:
        choose(_selected + 1);
        return true;
    case PLAT_SCANCODE_HOME:
        choose(0);
        return true;
    case PLAT_SCANCODE_END:
        choose(items().count() - 1);
        return true;
    default:
        return false;
    }
}

bool UIComboBox::onText(uint32_t codepoint, uint32_t modifiers)
{
    int k;
    if ((modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT)) || codepoint < 0x20) {
        return false;
    }
    k = items().findByInitial(UIHotkeyLabel::fold(codepoint), _selected);
    if (k >= 0) {
        choose(k);
    }
    return true;   /* letters choose items, never hotkeys */
}

bool UIComboBox::onMouse(const UIMouseEvent &e)
{
    if (e.kind == UI_MOUSE_DOWN && e.button == PLAT_MOUSE_LEFT) {
        openList();
        return true;
    }
    return false;
}
