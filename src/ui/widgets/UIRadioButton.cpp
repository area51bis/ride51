#include "ui/widgets/UIRadioButton.h"

#include "ui/widgets/UIRadioGroup.h"

UIRadioButton::UIRadioButton(UIRadioGroup *group, const char *label, int index)
    : UICheckControl(label, true), _group(group), _index(index)
{
}

bool UIRadioButton::checked() const
{
    return _group->selected() == _index;
}

void UIRadioButton::toggle()
{
    _group->choose(_index);
}

bool UIRadioButton::onKey(const UIKeyEvent &e)
{
    int step;
    if (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT)) {
        return UICheckControl::onKey(e);
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_UP:
    case PLAT_SCANCODE_LEFT:
        step = -1;
        break;
    case PLAT_SCANCODE_DOWN:
    case PLAT_SCANCODE_RIGHT:
        step = 1;
        break;
    default:
        return UICheckControl::onKey(e);
    }
    _group->choose((_index + step + _group->count()) % _group->count());
    return true;
}
