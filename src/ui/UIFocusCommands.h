/*
 * ui/UIFocusCommands.h - Commands that act on whatever has the keyboard
 * focus: Undo, Redo, Cut, Copy, Paste, Select all (03 §8).
 *
 * Such a command is registered once in the command table with this object
 * as its handler, so menus, context menus, toolbars and shortcuts show and
 * run it like any other command. Whether it is enabled and what it does is
 * asked of the focused widget, then of its ancestors, through
 * UIWidget::focusCommandState and runFocusCommand: the first widget that
 * knows the command decides. With nothing that knows it, it is disabled.
 * While a menu is open the focus is on the menu, so the widget asked is
 * the one that had the focus before and gets it back
 * (UIScreen::commandFocus): an Edit menu or a context menu shows Copy
 * enabled when the field behind it has a selection.
 *
 * The screen owns one of these and registers the standard edit commands
 * (UI_COMMAND_UNDO, _REDO, _CUT, _COPY, _PASTE, _SELECT_ALL), code editor
 * commands (UI_COMMAND_COMPLETE Ctrl+Space, _DOCUMENTATION Ctrl+Q,
 * _PARAMETER_INFO Ctrl+P) and
 * document commands (UI_COMMAND_DOCUMENT_CLOSE, _NEXT, _PREVIOUS) in the
 * table it is given
 * (UIScreen::setCommands). Applications may route their own commands to
 * the focus the same way with add().
 *
 * Ownership: does not own the screen or the tables.
 * Thread-safety: UI thread only.
 */
#ifndef UI_FOCUS_COMMANDS_H
#define UI_FOCUS_COMMANDS_H

#include "ui/UICommandTable.h"

class UIScreen;
class UIWidget;

class UIFocusCommands : public UICommandHandler {
public:
    explicit UIFocusCommands(UIScreen *screen);

    /* Registers a command handled by the focused widget (or an ancestor). */
    UICommandId add(UICommandTable &table, UICommandId id, const char *label,
                    UIShortcut shortcut);
    /* Registers the standard edit and document commands that `table` does
     * not have yet. */
    void        addStandardCommands(UICommandTable &table);
    /* Makes this screen's focus handle the standard commands of `table`
     * (an application with several windows: the one with the system
     * focus changed, UIApplication). */
    void        takeStandardCommands(UICommandTable &table);

    virtual bool commandEnabled(UICommandId id);
    virtual void commandExecute(UICommandId id);

private:
    UIScreen *_screen;

    /* The first widget from the focus up that knows `id`, or NULL. */
    UIWidget *target(UICommandId id, bool *enabled) const;
};

#endif /* UI_FOCUS_COMMANDS_H */
