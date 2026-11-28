/*
 * ui/widgets/UIRadioButton.h - One option of a UIRadioGroup (spec §4.3).
 *
 * Radio buttons exist only inside a group, which creates, owns and lays
 * them out (UIRadioGroup::addOption). Choosing one (click, Space, hotkey,
 * arrow keys) asks the group to select it.
 */
#ifndef UI_WIDGETS_RADIO_BUTTON_H
#define UI_WIDGETS_RADIO_BUTTON_H

#include "ui/widgets/UICheckControl.h"

class UIRadioGroup;

class UIRadioButton : public UICheckControl {
public:
    bool checked() const;
    /* Index of this option in its group. */
    int index() const { return _index; }

    /* Arrow keys move the choice within the group. */
    virtual bool onKey(const UIKeyEvent &e);

protected:
    virtual void         toggle();
    virtual UICheckState mark() const { return checked() ? UI_CHECK_ON : UI_CHECK_OFF; }

private:
    friend class UIRadioGroup;

    UIRadioButton(UIRadioGroup *group, const char *label, int index);

    UIRadioGroup *_group;
    int           _index;
};

#endif /* UI_WIDGETS_RADIO_BUTTON_H */
