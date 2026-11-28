/*
 * ui/dock/UIDockCommands.h - The commands of the dock area (11 §4, D-031,
 * D-033), so panels are organized with the keyboard too:
 *
 *   ui.dock.modeDocked    Dock (the panel menu)
 *   ui.dock.modeFloat     Float (the panel menu)
 *   ui.dock.modeWindow    Window: in a window of the system (the panel
 *                         menu; only with a window host)
 *   ui.dock.hide          Hide panel                    Shift+Esc
 *   ui.dock.hideAll       Hide all panels (again: back)  Ctrl+Shift+F12
 *   ui.dock.maximize      Maximize panel or restore     Ctrl+Shift+'
 *   ui.dock.toDocuments   Go to the documents           Esc
 *   ui.dock.lastPanel     Last panel                    F12
 *   ui.dock.next          Next panel                    Ctrl+F6
 *   ui.dock.previous      Previous panel                Ctrl+Shift+F6
 *   ui.dock.menu          Panel menu                    Alt+-
 *   ui.dock.stretchLeft, …Right, …Up, …Down       Ctrl+Shift+arrows
 *   ui.dock.storeDefault  Store the layout as the default one
 *   ui.dock.restoreDefault Restore the default layout
 *   ui.dock.saveLayout    Save the layout with a name…
 *   ui.dock.layouts       Named layouts: apply, delete…
 *   ui.panel.<id>         one per panel: show and focus it, or hide it
 *                         when it has the focus (its label; shortcut from
 *                         the panel)
 *
 * They act on the active panel (the one holding the command focus, in
 * the window that has the system's focus);
 * maximize acts on the document area when no panel has it. The view mode
 * and shown panels show checked in menus.
 *
 * Ownership: owned by the dock area; does not own the table.
 */
#ifndef UI_DOCK_DOCK_COMMANDS_H
#define UI_DOCK_DOCK_COMMANDS_H

#include "ui/UIMenu.h"

class UIDockArea;
class UIDockPanel;

class UIDockCommands : public UICommandHandler {
public:
    static const char PANEL_PREFIX[];   /* "ui.panel." */

    explicit UIDockCommands(UIDockArea *area);

    /* Registers the ui.dock.* commands (or takes them over from a
     * previous dock area). */
    void addCommands(UICommandTable &table);
    /* The menu of a panel (the [≡] button, the right button on its tabs,
     * Alt+-): its view mode. Owned by the caller. */
    static UIMenu *panelMenu();
    /* The application's menu of panels and layouts: `panels` (taken), the
     * navigation, hide and maximize commands, the bars, the layouts. */
    static UIMenu *dockMenu(const char *label, UIMenu *panels);

    virtual bool commandEnabled(UICommandId id);
    virtual bool commandChecked(UICommandId id);
    virtual void commandExecute(UICommandId id);

private:
    typedef void (UIDockCommands::*Action)(int arg);
    typedef bool (UIDockCommands::*Condition)(int arg);
    struct Def;
    static const Def DEFS[];

    UIDockArea *_area;

    const Def   *find(UICommandId id) const;
    UIDockPanel *panelOf(UICommandId id) const;

    bool hasActive(int arg);
    bool canWindow(int arg);
    bool hasPanels(int arg);
    bool isMode(int mode);
    bool allHidden(int arg);
    bool isMaximized(int arg);
    bool hasNamed(int arg);

    void hide(int arg);
    void hideAll(int arg);
    void maximize(int arg);
    void toDocuments(int arg);
    void lastPanel(int arg);
    void next(int dir);
    void menu(int arg);
    void setMode(int mode);
    void stretch(int side);
    void storeDefault(int arg);
    void restoreDefault(int arg);
    void saveLayout(int arg);
    void layouts(int arg);
};

#endif /* UI_DOCK_DOCK_COMMANDS_H */
