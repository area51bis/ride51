/*
 * ui/widgets/UICheckBox.h - Check box with three states (spec §4.3):
 * unchecked, checked and indeterminate.
 *
 * The user toggles between unchecked and checked; with setTristate(true)
 * the cycle is unchecked → checked → indeterminate → unchecked. The program
 * may set any state. Every change made by the user sends UI_NOTIFY_CHANGED.
 */
#ifndef UI_WIDGETS_CHECK_BOX_H
#define UI_WIDGETS_CHECK_BOX_H

#include "ui/widgets/UICheckControl.h"

class UICheckBox : public UICheckControl {
public:
    explicit UICheckBox(const char *label, UICheckState state = UI_CHECK_OFF);

    UICheckState state() const { return _state; }
    bool         checked() const { return _state == UI_CHECK_ON; }
    void         setState(UICheckState state);
    void         setTristate(bool tristate) { _tristate = tristate; }
    bool         tristate() const { return _tristate; }

protected:
    virtual void         toggle();
    virtual UICheckState mark() const { return _state; }

private:
    UICheckState _state;
    bool         _tristate;
};

#endif /* UI_WIDGETS_CHECK_BOX_H */
