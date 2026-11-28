/*
 * ui/widgets/UICommandStrip.h - Base of the bars that show a row of
 * commands: the status bar and the toolbar (spec §4.3, 11 §4).
 *
 * Items are commands of the command table, laid out left to right; a
 * subclass measures and paints them through the look. A left click on an
 * item runs its command when released on the same item; meanwhile the
 * item shows pressed. Labels, shortcuts and the enabled state come from
 * the table, so a command is described in exactly one place, and disabled
 * commands are greyed out and do nothing. The strip watches its commands
 * (UIScreen::watchCommands): when one is enabled or disabled, by a focus
 * change or by the application, it repaints before the next frame.
 *
 * The bars do not take the focus: their commands are reached from the
 * keyboard through their shortcuts and the menus.
 *
 * Ownership: the strip owns its items; ids refer to texts that must
 * outlive the strip (UICommandId), the table is not owned.
 */
#ifndef UI_WIDGETS_COMMAND_STRIP_H
#define UI_WIDGETS_COMMAND_STRIP_H

#include "core/array.h"
#include "ui/UILook.h"

class UICommandStrip : public UIWidget {
public:
    virtual ~UICommandStrip();

    UICommandTable *commands() const { return _commands; }
    void            clear();
    int             itemCount() const { return (int)_items.count; }
    /* The command of item `i`; empty for a separator. */
    UICommandId     itemCommand(int i) const { return item(i).id; }
    bool            isSeparator(int i) const { return item(i).separator; }

    /* The item at a local x (separators excluded), or -1. */
    int itemAt(int x) const;
    /* The local x where item `i` starts. */
    int itemX(int i) const;
    /* The item held down by the mouse, or -1. */
    int pressedItem() const { return _pressed; }

    virtual bool onMouse(const UIMouseEvent &e);
    virtual void refreshCommandState();

protected:
    explicit UICommandStrip(UICommandTable *commands);

    /* `text` is what the bar shows for it (may be NULL: the subclass
     * decides from the command). */
    void addItem(UICommandId id, const char *text, bool separator);
    const UIString &itemText(int i) const { return item(i).text; }

    /* Items laid out from the start of the bar. Default: all of them. */
    virtual int shownCount() const;
    virtual int firstItemX(const UILook &look) const = 0;
    virtual int itemWidth(const UILook &look, int i) const = 0;
    /* A left press that hit no item. Return true when used. Default: false. */
    virtual bool pressOutsideItems(const UIMouseEvent &e);
    /* Subclasses call it from paint(): registers the strip with its screen
     * and remembers the states it shows. */
    void painting();

private:
    struct Item {
        UICommandId id;
        UIString    text;
        bool        separator;
        bool        shownEnabled;   /* state when last painted */
    };

    UICommandTable *_commands;
    CoreArray       _items;     /* Item* */
    int             _pressed;   /* item held down, or -1 */

    Item &item(int i) const { return **CORE_ARRAY_AT(&_items, Item *, (size_t)i); }
};

#endif /* UI_WIDGETS_COMMAND_STRIP_H */
