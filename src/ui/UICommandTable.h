/*
 * ui/UICommandTable.h - Commands and shortcuts (02 §7, 03 §8, 11 §4).
 *
 * Every user action is a command, defined once: its id (a readable string
 * such as "file.open", also its name in key-binding files; UICommandId),
 * translatable label with its hotkey letter, default shortcut, and a
 * handler that says whether it is enabled and executes it. Menus, the
 * status bar and key bindings refer to commands by id and never contain
 * logic. Lookups scan the table (a few hundred commands at most).
 *
 * Ownership: the table owns its command records, not the handlers.
 * Thread-safety: UI thread only.
 */
#ifndef UI_COMMAND_TABLE_H
#define UI_COMMAND_TABLE_H

#include "core/array.h"
#include "core/str.h"
#include "plat/keys.h"
#include "ui/UICommandId.h"
#include "ui/UIHotkeyLabel.h"
#include "ui/UIIcon.h"

/* Whether shortcuts are shown as macOS shows them (UICommandTable::shortcutLabel). */
#if defined(CORE_OS_MACOS)
#define UI_SHORTCUT_LABEL_MAC true
#else
#define UI_SHORTCUT_LABEL_MAC false
#endif

struct UIShortcut {
    PlatKey  key;          /* PLAT_KEY_NONE = no shortcut */
    uint32_t modifiers;    /* PLAT_MOD_CTRL | PLAT_MOD_SHIFT | PLAT_MOD_ALT */

    UIShortcut() : key(PLAT_KEY_NONE), modifiers(0) {}
    UIShortcut(PlatKey k, uint32_t m) : key(k), modifiers(m) {}
    bool empty() const { return key == PLAT_KEY_NONE; }
};

/* Implemented by whoever performs commands (the IDE, a dialog…). */
class UICommandHandler {
public:
    virtual ~UICommandHandler();
    virtual bool commandEnabled(UICommandId id);   /* default: true */
    /* Whether the command shows checked in menus (a mode, an option that
     * is on). Default: false. */
    virtual bool commandChecked(UICommandId id);
    virtual void commandExecute(UICommandId id) = 0;
};

class UICommandTable {
public:
    UICommandTable();
    ~UICommandTable();

    /* Registers a command; the id and the label are copied. Returns the id
     * referring to the table's copy. Ids are unique and not standard. */
    UICommandId add(UICommandId id, const char *label, UIShortcut shortcut,
                    UICommandHandler *handler);

    bool               exists(UICommandId id) const;
    /* Gives an existing command another handler (the object that had it
     * was replaced, e.g. a new screen of an application started again).
     * Returns the id referring to the table's copy. */
    UICommandId        setHandler(UICommandId id, UICommandHandler *handler);
    const UIHotkeyLabel &label(UICommandId id) const;
    UIShortcut         shortcut(UICommandId id) const;
    void               setShortcut(UICommandId id, UIShortcut shortcut);
    /* The command's icon (toolbars and menus of looks that draw icons);
     * UI_ICON_NONE by default. */
    UIIcon             icon(UICommandId id) const;
    void               setIcon(UICommandId id, UIIcon icon);

    bool enabled(UICommandId id) const;
    bool checked(UICommandId id) const;
    /* Executes if enabled; returns whether it ran. */
    bool execute(UICommandId id) const;

    /* Command bound to a key press, or an empty id. Letter keys match
     * case-insensitively. */
    UICommandId findShortcut(PlatKey key, uint32_t modifiers) const;

    /* A shortcut as files keep it, e.g. "Ctrl+S", "Alt+X", "F9" (appended to `out`). */
    static void formatShortcut(UIShortcut shortcut, CoreStrBuf *out);
    /* A shortcut as the user sees it on this system (menus, tooltips, the keymap's list): the
     * same as formatShortcut, but on macOS as its programs show it, the modifiers as symbols
     * in Apple's order, Ctrl being Command: "\xE2\x87\xA7\xE2\x8C\x98O" (Shift+Command+O). `mac`
     * says which (UI_SHORTCUT_LABEL_MAC: this system's). */
    static void shortcutLabel(UIShortcut shortcut, CoreStrBuf *out,
                              bool mac = UI_SHORTCUT_LABEL_MAC);
    /* The other way ("ctrl+shift+f9" too); "" is no shortcut. False if it names no key. */
    static bool parseShortcut(const char *text, UIShortcut *out);

    /* ---- Keymaps ---- */
    /* The commands in the order added. */
    int         count() const;
    UICommandId idAt(int index) const;
    /* The shortcut a command was added with (setShortcut changes the current one). */
    UIShortcut  defaultShortcut(UICommandId id) const;
    /* Every command back to its default shortcut. */
    void        resetShortcuts();

private:
    struct Entry;
    CoreArray _entries;   /* Entry* */

    Entry *find(UICommandId id) const;

    UICommandTable(const UICommandTable &);
    UICommandTable &operator=(const UICommandTable &);
};

#endif /* UI_COMMAND_TABLE_H */
