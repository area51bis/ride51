/*
 * ui/UIMenu.h - Menu structure (data only; 03 §8, 11 §4).
 *
 * A menu has a label ("&File") and entries: commands, separators and
 * submenus. Command entries show the command's label and shortcut from the
 * command table, so a command is described in exactly one place.
 *
 * Ownership: a menu owns its submenus.
 */
#ifndef UI_MENU_H
#define UI_MENU_H

#include "core/array.h"
#include "ui/UICommandTable.h"

class UIMenu {
public:
    enum EntryKind { ENTRY_COMMAND, ENTRY_SEPARATOR, ENTRY_SUBMENU };

    struct Entry {
        EntryKind   kind;
        UICommandId command;   /* ENTRY_COMMAND */
        UIMenu     *submenu;   /* ENTRY_SUBMENU (owned) */
    };

    explicit UIMenu(const char *label);
    virtual ~UIMenu();   /* a menu may hear its end (a context menu's state) */

    const UIHotkeyLabel &label() const { return _label; }

    void addCommand(UICommandId id);
    void addSeparator();
    void addSubmenu(UIMenu *menu);   /* takes ownership */
    /* Removes every entry (deleting the submenus): a menu whose entries
     * change, filled again before it next opens. */
    void clear();

    int          count() const { return (int)_entries.count; }
    const Entry &entry(int i) const { return *CORE_ARRAY_AT(&_entries, Entry, (size_t)i); }

private:
    UIHotkeyLabel _label;
    CoreArray     _entries;   /* Entry */

    UIMenu(const UIMenu &);
    UIMenu &operator=(const UIMenu &);
};

#endif /* UI_MENU_H */
