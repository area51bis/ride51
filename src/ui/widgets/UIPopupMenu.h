/*
 * ui/widgets/UIPopupMenu.h - A menu shown at a point: popup menus and
 * context menus (spec §4.3).
 *
 * show() opens a menu session (UIMenuSession: keys, mouse, submenus) with
 * the menu's popup at a point of a widget, moved as needed to stay on
 * screen. Its entries are commands of the screen's command table, so they
 * show their labels, shortcuts and enabled state from there, and the
 * chosen one runs after the menu closed and the focus is back on the
 * widget that had it. Commands that act on the focused widget (Cut, Copy,
 * Paste: UIFocusCommands) therefore reach the widget the menu was opened
 * for.
 *
 * Context menus: a widget opens one from UIWidget::onContextMenu, which
 * the screen calls for a right-button press nobody handled, Shift+F10 and
 * the Menu key. The press has already moved the focus to the widget (or
 * its nearest focusable ancestor).
 *
 *   bool Editor::onContextMenu(int x, int y, bool keyboard)
 *   {
 *       UIMenu *menu = new UIMenu("");
 *       menu->addCommand(UI_COMMAND_CUT);
 *       ...
 *       return UIPopupMenu::show(this, menu, UIPoint(x, y));
 *   }
 *
 * Ownership: show() takes the menu, and deletes it when the session ends
 * (also when it cannot open).
 */
#ifndef UI_WIDGETS_POPUP_MENU_H
#define UI_WIDGETS_POPUP_MENU_H

#include "ui/UIMenu.h"
#include "ui/UIWidget.h"

class UIPopupMenu {
public:
    /* Opens `menu` with its top-left corner at `at`, local to `owner`.
     * Returns false (and deletes the menu) when it cannot open: the owner
     * is not on a screen with a command table, or the menu is empty. */
    static bool show(UIWidget *owner, UIMenu *menu, UIPoint at);
};

#endif /* UI_WIDGETS_POPUP_MENU_H */
