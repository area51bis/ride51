/*
 * ui/widgets/UIToolBar.h - A row of command buttons (spec §4.3 Toolbar).
 *
 * Each item is a command of the command table shown as a short text (by
 * default its label without the hotkey mark; a glyph such as "►" works
 * too), plus separators. Clicking an item runs the command; disabled
 * commands are greyed out (UICommandStrip). Resting the pointer on an item
 * shows its label and shortcut as a tooltip ("Run (F9)").
 *
 * An item may hold several commands, one shown at a time (Build, and
 * Cancel build while it builds: addAlternative), or be a widget (a
 * drop-down list: addWidget), placed in its room at its preferred size,
 * centered; one that does not fit is hidden, and the "»" menu leaves it out.
 * A widget whose preferred size changes lays the bar out again (layout).
 *
 * When the items do not all fit, the bar ends in a "»" mark; pressing it
 * opens a popup menu (UIPopupMenu) with the commands that are not shown.
 *
 * The toolbar does not take the focus; its commands are reached from the
 * keyboard through their shortcuts and the menus. UIAppRoot places one
 * under the menu bar (setToolBar).
 */
#ifndef UI_WIDGETS_TOOL_BAR_H
#define UI_WIDGETS_TOOL_BAR_H

#include "ui/widgets/UICommandStrip.h"

class UIToolBar : public UICommandStrip {
public:
    explicit UIToolBar(UICommandTable *commands);

    /* `text` is what the bar shows (NULL: the command's label). */
    void addCommand(UICommandId id, const char *text = NULL);
    /* A command that takes the place of the one added last while it is enabled, or when
     * `chooser` says so (UICommandStrip). */
    void addAlternative(UICommandId id, const UICommandChooser *chooser = NULL,
                        const char *text = NULL);
    void addSeparator();
    /* `widget` as an item (the bar owns it, as its child). */
    void addWidget(UIWidget *widget) { UICommandStrip::addWidget(widget); }

    /* Whether some items do not fit (the more mark is shown). */
    bool hasMore() const { return shownCount() < itemCount(); }
    /* Opens the menu of the items that do not fit, as the more mark does. */
    bool openMore();

    virtual void paint(UIPaintContext &ctx);
    virtual void layout();
    virtual bool tooltipAt(int x, int y, UIString *out, UIRect *area) const;

protected:
    virtual int  shownCount() const;
    virtual int  firstItemX(const UILook &look) const { return look.toolBarStart(); }
    virtual int  itemWidth(const UILook &look, int i) const;
    virtual bool pressOutsideItems(const UIMouseEvent &e);

private:
    UIToolItemView view(int i) const;
    /* Where the more mark starts (local x). */
    int            moreX() const;
};

#endif /* UI_WIDGETS_TOOL_BAR_H */
