/*
 * ui/widgets/UIMenuSession.h - The modal session that drives open menus:
 * the drop-down menus of a menu bar (UIMenuBar) and popup and context
 * menus (UIPopupMenu).
 *
 * A session is a popup session (UIPopupSession) that shows a stack of menu
 * popups, the first one and the submenus opened from it.
 *   Keys: Up/Down/Home/End move, Enter or Right opens a submenu, Enter runs
 *   a command, Left and Esc close one level, letters choose items by their
 *   hotkey. A command shortcut closes the menus and runs the command.
 *   Mouse: pointing selects (and opens a submenu, which stays open while
 *   the pointer moves along its entry), releasing the button on an item
 *   runs it, a press outside every popup closes the session.
 * A release only runs an item after the pointer moved or a button was
 * pressed inside the session, so the release of the press that opened a
 * menu under the pointer does not choose an item by accident.
 *
 * The chosen command runs after the menus are closed and the focus is back
 * where it was, so it behaves as when run by its shortcut.
 *
 * Subclasses add what is specific: the menu bar (switching menus, its own
 * area under the mouse), the popup menu (one menu at a point).
 *
 * Ownership: the session owns its popups, not the menus they show.
 */
#ifndef UI_WIDGETS_MENU_SESSION_H
#define UI_WIDGETS_MENU_SESSION_H

#include "ui/UIMenu.h"
#include "ui/widgets/UIPopupSession.h"

class UIMenuPopup;

class UIMenuSession : public UIPopupSession {
public:
    enum { MAX_DEPTH = 8 };

    explicit UIMenuSession(UICommandTable *commands);
    virtual ~UIMenuSession();

    UICommandTable *commands() const { return _commands; }
    /* Popups shown (0 while a menu bar is only highlighted). */
    int  depth() const { return _depth; }
    /* The menu of popup `level`, and its selected item (-1 = none). */
    UIMenu *menuAt(int level) const;
    int     selectedAt(int level) const;

    /* Ends the session; then runs `command` (unless it is empty). */
    void finish(UICommandId command);

    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);
    virtual bool onMouse(const UIMouseEvent &e);

protected:
    /* Shows `menu` with its top-left corner at `at` (session units), moved
     * as needed to stay inside the session. */
    void openPopup(UIMenu *menu, UIPoint at);
    /* Closes the popups above level `keep`. */
    void closePopups(int keep);

    /* ---- Hooks (defaults suit a single popup menu) --------------------- */

    /* Esc with one popup or none shown. Default: finish. */
    virtual void escapeLastLevel();
    /* Left/Right that no popup used (dir -1/+1). Default: nothing. */
    virtual void moveSideways(int dir);
    /* Up, Down or Enter with no popup shown. Default: nothing. */
    virtual void openFromKeyboard();
    /* Alt+letter (`cp` folded). Return true when used. Default: false. */
    virtual bool altHotkey(uint32_t cp);
    /* A letter typed with no popup shown. Default: nothing. */
    virtual void hotkeyWithoutPopup(uint32_t cp);
    /* A mouse event outside every popup (session units). Return true when
     * it was used; otherwise a press closes the session. Default: false. */
    virtual bool mouseOutside(const UIMouseEvent &e);
    /* Whether the shortcut of `id` closes the menus instead of running
     * the command (the shortcut that opened them). Default: false. */
    virtual bool closesMenus(UICommandId id) const;
    /* The session is ending (before the focus goes back). */
    virtual void finishing();

private:
    UICommandTable *_commands;
    UIMenuPopup    *_popups[MAX_DEPTH];
    int             _depth;
    bool            _armed;   /* the mouse moved or pressed inside the session */

    UIMenuPopup *top() const { return _depth ? _popups[_depth - 1] : NULL; }
    int  levelOf(const UIMenuPopup *p) const;
    void hoverItem(int level, int item);
    void findPopupItem(int x, int y, int *level, int *item) const;
    void activateItem(UIMenuPopup *p, int i);
};

#endif /* UI_WIDGETS_MENU_SESSION_H */
