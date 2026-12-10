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
 * An item may hold several commands that take turns in its place
 * (Build that becomes Cancel build while it builds): it shows
 * the first of the others that replaces the first one now (by default,
 * one that is enabled; or as its chooser says), else the first
 * (addAlternative). The choice is asked again before
 * each frame, as the enabled states are.
 *
 * An item may also be a widget of its own (a toolbar's drop-down list):
 * a child of the strip, which places it in the item's room (addWidget).
 *
 * The bars do not take the focus: their commands are reached from the
 * keyboard through their shortcuts and the menus.
 *
 * Ownership: the strip owns its items (and, as their parent, their
 * widgets); ids refer to texts that must outlive the strip (UICommandId),
 * the table is not owned.
 */
#ifndef UI_WIDGETS_COMMAND_STRIP_H
#define UI_WIDGETS_COMMAND_STRIP_H

#include "core/array.h"
#include "ui/UILook.h"

/* Says which command an item of several shows: whoever knows the state
 * they depend on (a debugger, a builder). */
class UICommandChooser {
public:
    virtual ~UICommandChooser() {}
    /* Whether `id`, one of an item's other commands, takes the place of
     * its first one now. */
    virtual bool commandReplaces(UICommandId id) const = 0;
};

class UICommandStrip : public UIWidget {
public:
    virtual ~UICommandStrip();

    UICommandTable *commands() const { return _commands; }
    void            clear();
    int             itemCount() const { return (int)_items.count; }
    /* The command item `i` shows; empty for a separator or a widget. */
    UICommandId     itemCommand(int i) const { return item(i).id; }
    bool            isSeparator(int i) const { return item(i).separator; }
    /* The widget item `i` is, or NULL. */
    UIWidget       *itemWidget(int i) const { return item(i).widget; }

    /* The command item at a local x (separators and widgets excluded), or -1. */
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
    /* An item that is `widget`, made the strip's child. */
    void addWidget(UIWidget *widget);
    /* Another command for the item added last, shown in its place while it is enabled, or
     * when `chooser` (not owned; NULL: by the enabled state) says so. */
    void addAlternative(UICommandId id, const char *text, const UICommandChooser *chooser);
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
        UICommandId             id;         /* the one shown */
        UIString                text;
        bool                    separator;
        UIWidget               *widget;         /* a widget item's (a child), or NULL */
        bool                    shownEnabled;   /* state when last painted */
        Item                   *next;      /* the next of an item's commands, or NULL */
        const UICommandChooser *chooser;   /* of the others: when they are shown, or NULL */
        Item                   *painted;   /* of an item's first: the command last painted */
    };

    UICommandTable *_commands;
    CoreArray       _items;     /* Item* */
    int             _pressed;   /* item held down, or -1 */

    Item &item(int i) const { return *shown(*CORE_ARRAY_AT(&_items, Item *, (size_t)i)); }
    /* Whether `it` is a command (not a separator nor a widget). */
    static bool isCommand(const Item &it) { return !it.separator && it.widget == NULL; }
    /* The command of an item that shows now. */
    Item        *shown(Item *it) const;
    static Item *make(UICommandId id, const char *text, bool separator,
                      const UICommandChooser *chooser);
};

#endif /* UI_WIDGETS_COMMAND_STRIP_H */
