/*
 * ui/widgets/UIMenuBar.h - Menu bar with drop-down menus (spec §4.3).
 *
 * While a menu is open, a menu session (UIMenuSession: the keys and mouse
 * of open menus) receives all input. Besides, Left/Right change menu, Esc
 * on a menu goes back to the highlighted bar, Alt+letter switches menu;
 * clicking a bar item opens it and pointing at another item while a menu
 * is open switches to it.
 *
 * Command shortcuts also work while a menu is open: they close the menus
 * and run the command. The command that opens the bar (e.g. F10) closes it
 * instead (setActivateCommand).
 *
 * Ownership: the bar owns its menus. Commands are looked up in the table
 * given at construction (not owned).
 */
#ifndef UI_WIDGETS_MENU_BAR_H
#define UI_WIDGETS_MENU_BAR_H

#include "core/array.h"
#include "ui/UIMenu.h"
#include "ui/UIWidget.h"

class UIMenuBarSession;

class UIMenuBar : public UIWidget {
public:
    explicit UIMenuBar(UICommandTable *commands);
    virtual ~UIMenuBar();

    void    addMenu(UIMenu *menu);   /* takes ownership */
    int     menuCount() const { return (int)_menus.count; }
    UIMenu *menu(int i) const { return *CORE_ARRAY_AT(&_menus, UIMenu *, (size_t)i); }
    UICommandTable *commands() const { return _commands; }

    /* Highlights the first menu for keyboard navigation (e.g. F10). */
    void activate();
    /* The command bound to activate(): its shortcut closes an open menu. */
    void setActivateCommand(UICommandId id) { _activateCommand = id; }
    UICommandId activateCommand() const { return _activateCommand; }
    /* Opens menu `index` with its items shown. */
    void openMenu(int index);
    /* Opens the menu whose hotkey letter is `cp` (Alt+letter). */
    bool openByHotkey(uint32_t cp);
    bool sessionActive() const { return _session != NULL; }

    /* Layout of the items, shared by painting and hit testing. */
    int itemAt(int x) const;    /* local x -> menu index, or -1 */
    int itemX(int index) const;

    virtual void paint(UIPaintContext &ctx);
    virtual bool onMouse(const UIMouseEvent &e);

private:
    friend class UIMenuBarSession;

    UICommandTable *_commands;
    UICommandId     _activateCommand;
    CoreArray       _menus;      /* UIMenu* */
    int             _selected;   /* highlighted item while a session runs */
    UIMenuBarSession *_session;

    void startSession(int index, bool open);
    void setSelected(int index);
};

#endif /* UI_WIDGETS_MENU_BAR_H */
