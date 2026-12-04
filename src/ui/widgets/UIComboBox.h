/*
 * ui/widgets/UIComboBox.h - Drop-down list: one choice among fixed items
 * (spec §4.3). For free text with suggestions, see UIComboInput.
 *
 * The field shows the chosen item, with an arrow at its right end.
 * Keyboard: Up/Down, Home/End choose the previous/next/first/last item;
 * typing a letter chooses the next item starting with it; Alt+Down, Alt+Up
 * or F4 opens the list (UIDropDown). Mouse: a press opens the list. Every
 * choice made by the user sends UI_NOTIFY_CHANGED; setSelected does not.
 * Enter is left to the window's default button.
 * Its preferred width is its longest item's, up to MAX_PREFERRED_CHARS (a
 * dialog is not made wide by one long item); the list shows them whole.
 */
#ifndef UI_WIDGETS_COMBO_BOX_H
#define UI_WIDGETS_COMBO_BOX_H

#include "ui/widgets/UIDropDown.h"

class UIComboBox : public UIWidget, public UIDropDownOwner {
public:
    enum { MAX_PREFERRED_CHARS = 32, MINIMUM_CHARS = 6 };

    UIComboBox();

    /* -1 = none. Setting it does not notify. */
    int  selected() const { return _selected; }
    void setSelected(int index);
    /* The chosen item's text ("" when none). */
    const char *selectedText() const;

    /* The characters of the chosen item it shows at least when there is little room
     * (MINIMUM_CHARS by default; fewer for a toolbar's lists that share a narrow row). */
    void setMinimumChars(int chars) { _minimumChars = chars; }

    /* Opens the list, as Alt+Down does. */
    void openList();

    virtual void   paint(UIPaintContext &ctx);
    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const { return o == UI_HORIZONTAL; }
    virtual bool   onKey(const UIKeyEvent &e);
    virtual bool   onText(uint32_t codepoint, uint32_t modifiers);
    virtual bool   onMouse(const UIMouseEvent &e);
    virtual void   dropDownChosen(int index);

protected:
    virtual void dropDownStateChanged();

private:
    int _selected;
    int _minimumChars;

    /* A choice made by the user: select and notify if it changed. */
    void choose(int index);
};

#endif /* UI_WIDGETS_COMBO_BOX_H */
