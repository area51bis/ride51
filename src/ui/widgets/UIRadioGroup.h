/*
 * ui/widgets/UIRadioGroup.h - A set of mutually exclusive options (spec
 * §4.3), one UIRadioButton per row.
 *
 * Keyboard: the group is a single Tab stop, on its chosen option (the
 * first one while nothing is chosen); the arrow keys move the choice and
 * the focus together; Space and the hotkeys choose an option. Every choice
 * made by the user sends UI_NOTIFY_CHANGED from the group.
 *
 * Ownership: the group owns its radio buttons.
 */
#ifndef UI_WIDGETS_RADIO_GROUP_H
#define UI_WIDGETS_RADIO_GROUP_H

#include "ui/widgets/UIRadioButton.h"

class UIRadioGroup : public UIWidget {
public:
    UIRadioGroup();

    /* Adds an option ("&Label") below the others; returns its index. */
    int addOption(const char *label);
    int count() const { return _count; }
    UIRadioButton *option(int index) const;

    /* -1 = none. Setting it does not notify. */
    int  selected() const { return _selected; }
    void setSelected(int index);

    /* What the user's choice does: select, focus the option, notify. */
    void choose(int index);

    virtual void   layout();
    virtual UISize preferredSize() const;

private:
    int _count;
    int _selected;

    /* Only the chosen option takes the Tab focus. */
    void updateTabStop();
    int  gap() const;
};

#endif /* UI_WIDGETS_RADIO_GROUP_H */
