/*
 * ui/widgets/UIComboInput.h - Text field with a drop-down list of
 * suggestions, e.g. earlier searches (spec §4.3, editable combo box).
 *
 * It is a UITextInput (all its editing keys and mouse actions) with an
 * arrow at its right end. Alt+Down, Alt+Up or F4, or a press on the arrow,
 * opens the list (UIDropDown) with the item equal to the text highlighted.
 * Choosing an item replaces the text, selects it all and sends
 * UI_NOTIFY_CHANGED. The items are plain suggestions: the text may be
 * anything.
 */
#ifndef UI_WIDGETS_COMBO_INPUT_H
#define UI_WIDGETS_COMBO_INPUT_H

#include "ui/widgets/UIDropDown.h"
#include "ui/widgets/UITextInput.h"

class UIComboInput : public UITextInput, public UIDropDownOwner {
public:
    explicit UIComboInput(int maxChars = 0);

    /* Opens the list, as Alt+Down does. */
    void openList();

    virtual void paint(UIPaintContext &ctx);
    /* The field's, and the arrow. */
    virtual UISize preferredSize() const;
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual void dropDownChosen(int index);

protected:
    virtual UIRect fieldRect() const;
    virtual void   dropDownStateChanged();
};

#endif /* UI_WIDGETS_COMBO_INPUT_H */
