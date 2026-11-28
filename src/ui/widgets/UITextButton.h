/*
 * ui/widgets/UITextButton.h - A button drawn as its text only, without a
 * face or shadow (toolbars, inline actions; spec §4.3). It behaves exactly
 * like UIButton.
 */
#ifndef UI_WIDGETS_TEXT_BUTTON_H
#define UI_WIDGETS_TEXT_BUTTON_H

#include "ui/widgets/UIButton.h"

class UITextButton : public UIButton {
public:
    UITextButton(const char *label, UICommandId command)
        : UIButton(label, command, UI_BUTTON_TEXT) {}
};

#endif /* UI_WIDGETS_TEXT_BUTTON_H */
