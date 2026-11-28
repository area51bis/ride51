/*
 * ide/config/IDEKeymap.h - Which keys run which commands (D-072): a
 * keymap chosen among the ones RIDE51 brings, and the user's own changes
 * over it.
 *
 * The keymaps (presets):
 *   - "ride51"           RIDE51's: the shortcuts the commands are made
 *                        with (Borland's and IntelliJ's mixed, ui-map.md);
 *   - "borland"          Borland C++ 3.1's IDE: F2 Save, F3 Open, Alt+F3
 *                        Close, Alt+Backspace Undo, Shift+Del / Ctrl+Ins /
 *                        Shift+Ins, Ctrl+Y Delete line, F9 Make, Ctrl+F9
 *                        Run, F7 / F8 / F4, Ctrl+F2 Program reset, Ctrl+F4
 *                        Evaluate/Modify, F6 next window...;
 *   - "intellij"         IntelliJ IDEA's default keymap: Ctrl+F9 Build,
 *                        Shift+F10 Run, Shift+F9 Debug, Ctrl+Y Delete
 *                        line, Ctrl+Shift+Z Redo, Alt+F8 Evaluate, F2 next
 *                        problem... (its Linux one has the same keys for
 *                        every command RIDE51 has).
 * A keymap lists only what it changes from RIDE51's; a key it gives is
 * taken from any other command that had it. The user's changes (a
 * command and its key, "" for none) go over the keymap the same way.
 * apply() puts the result in a command table; the settings file keeps
 * the keymap's id and the changes ("keymap": {"preset": "...",
 * "keys": {"command": "Ctrl+K"}}).
 *
 * Ownership: owns its changes. Thread-safety: UI thread only.
 */
#ifndef IDE_CONFIG_KEYMAP_H
#define IDE_CONFIG_KEYMAP_H

#include "core/json.h"
#include "ui/UICommandTable.h"
#include "ui/UIStringList.h"

class IDEKeymap {
public:
    IDEKeymap();
    IDEKeymap(const IDEKeymap &other) : _preset(0) { assign(other); }
    IDEKeymap &operator=(const IDEKeymap &other)
    {
        assign(other);
        return *this;
    }
    void assign(const IDEKeymap &other);

    /* The keymaps RIDE51 brings. */
    static int         presetCount();
    static const char *presetId(int index);
    static const char *presetName(int index);   /* "IntelliJ IDEA" */
    static int         findPreset(const char *id);   /* -1: none */

    int  preset() const { return _preset; }
    void setPreset(int index);
    /* The user's changes. */
    int             changeCount() const { return _commands.count(); }
    const UIString &changedCommand(int i) const { return _commands.at(i); }
    const UIString &changedKeys(int i) const { return _keys.at(i); }
    /* `command` gets `keys` ("" none), over the keymap. */
    void setKeys(const char *command, const char *keys);
    void clearChanges();

    /* The command table's shortcuts: the commands' own, the keymap's, the changes. */
    void apply(UICommandTable &table) const;
    /* `command` gets `shortcut` in `table`, taken from any other command that had it. */
    static void bind(UICommandTable &table, UICommandId command, UIShortcut shortcut);

    /* The settings file's "keymap" member (`v`: its value, NULL: none). */
    void read(const CoreJsonValue *v);
    void write(CoreJsonWriter *w) const;

private:
    int          _preset;
    UIStringList _commands;
    UIStringList _keys;
};

#endif /* IDE_CONFIG_KEYMAP_H */
