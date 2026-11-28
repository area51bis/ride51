#include "ui/widgets/UIComboInput.h"

#include "ui/UILook.h"

UIComboInput::UIComboInput(int maxChars) : UITextInput(maxChars)
{
}

UIRect UIComboInput::fieldRect() const
{
    const UILook *l = look();
    int arrow = l ? l->comboArrowWidth() : 0;
    return UIRect(0, 0, CORE_MAX(rect().w - arrow, 0), rect().h);
}

void UIComboInput::openList()
{
    if (effectivelyEnabled()) {
        openDropDown(this, items().find(text().cStr()));
    }
}

void UIComboInput::dropDownChosen(int index)
{
    setText(items().at(index).cStr());
    selectAll();
    notify(UI_NOTIFY_CHANGED);
}

void UIComboInput::dropDownStateChanged()
{
    invalidate();
}

void UIComboInput::paint(UIPaintContext &ctx)
{
    UIComboView v;
    UITextInput::paint(ctx);
    v.text = NULL;
    v.len = 0;
    v.state = UILook::controlState(*this, false);
    v.open = dropDownOpen();
    ctx.look->paintComboArrow(ctx, UIDropDown::arrowRect(*ctx.look, localRect()), v);
}

bool UIComboInput::onKey(const UIKeyEvent &e)
{
    if (UIDropDown::isToggleKey(e)) {
        openList();
        return true;
    }
    return UITextInput::onKey(e);
}

bool UIComboInput::onMouse(const UIMouseEvent &e)
{
    const UILook *l = look();
    if (e.kind == UI_MOUSE_DOWN && e.button == PLAT_MOUSE_LEFT && l &&
        UIDropDown::arrowRect(*l, localRect()).contains(e.x, e.y)) {
        openList();
        return true;
    }
    return UITextInput::onMouse(e);
}

UISize UIComboInput::preferredSize() const
{
    const UILook *l = look();
    UISize s = UITextInput::preferredSize();
    return l ? UISize(s.w + l->comboArrowWidth(), s.h) : s;
}
