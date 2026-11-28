/*
 * ui/widgets/UIStatusBar.h - Status bar of command hints (spec §4.3).
 *
 * Each item is a command, shown as its shortcut and label ("F1 Help").
 * Clicking an item runs the command; disabled commands are greyed out
 * (UICommandStrip).
 */
#ifndef UI_WIDGETS_STATUS_BAR_H
#define UI_WIDGETS_STATUS_BAR_H

#include "ui/widgets/UICommandStrip.h"

class UIStatusBar : public UICommandStrip {
public:
    explicit UIStatusBar(UICommandTable *commands);

    void addCommand(UICommandId id) { addItem(id, NULL, false); }

    virtual void paint(UIPaintContext &ctx);

protected:
    virtual int firstItemX(const UILook &look) const { return look.statusBarStart(); }
    virtual int itemWidth(const UILook &look, int i) const;

private:
    /* The look's view of item `i`; its key text goes in `key`. */
    UIStatusItemView view(int i, UIString *key) const;
};

#endif /* UI_WIDGETS_STATUS_BAR_H */
