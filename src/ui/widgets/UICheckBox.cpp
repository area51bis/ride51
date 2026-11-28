#include "ui/widgets/UICheckBox.h"

UICheckBox::UICheckBox(const char *label, UICheckState state)
    : UICheckControl(label, false), _state(state), _tristate(false)
{
}

void UICheckBox::setState(UICheckState state)
{
    if (state != _state) {
        _state = state;
        invalidate();
    }
}

void UICheckBox::toggle()
{
    /* Next state by current state: two-state and three-state cycles. */
    static const UICheckState NEXT[2][3] = {
        { UI_CHECK_ON, UI_CHECK_OFF, UI_CHECK_OFF },   /* OFF, ON, MIXED → */
        { UI_CHECK_ON, UI_CHECK_MIXED, UI_CHECK_OFF },
    };
    setState(NEXT[_tristate ? 1 : 0][_state]);
    notify(UI_NOTIFY_CHANGED);
}
