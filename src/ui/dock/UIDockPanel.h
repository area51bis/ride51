/*
 * ui/dock/UIDockPanel.h - A panel the user organizes: the spec's
 * DockablePanel (spec §4.3, §4.4; 03 §6).
 *
 * A panel has a stable id ("project", "messages"), the id layouts are
 * saved with; a label ("&Project") for its tab, its bar button, its
 * command and menus; a side where it docks by default; and a content
 * widget that fills it. Panels are added to a dock area
 * (UIDockArea::addPanel), which places and moves them, and gives each one
 * a command "ui.panel.<id>" that shows and focuses it (hides it when it
 * already has the focus).
 *
 * Its state, kept by the dock area: the view mode (docked in the tree,
 * floating over it, or in a window of the system), the side it docks on
 * (where it goes back when it is docked again), and whether it is hidden
 * (hidden panels keep their place; a hidden panel in window mode closes
 * its window and has no group until it shows again).
 *
 * A panel is a focus scope: Tab stays inside it. Focus given to the panel
 * goes on to its first control.
 *
 * Every panel looks alike whatever it holds: its content is painted with
 * the look's panel theme (UILook::panelTheme: the editor's background
 * behind lists, trees and text, as the document area without documents)
 * and shows scroll bars only while what it shows does not fit.
 *
 * Ownership: the panel owns its content; the panel belongs to the tab
 * group that holds it (the dock area moves it between groups).
 */
#ifndef UI_DOCK_DOCK_PANEL_H
#define UI_DOCK_DOCK_PANEL_H

#include "ui/UIHotkeyLabel.h"
#include "ui/UITheme.h"
#include "ui/dock/UIDockNode.h"

class UIDockGroup;

/* Where a panel lives (the view mode). */
enum UIDockMode {
    UI_DOCK_MODE_DOCKED,   /* in the docking tree */
    UI_DOCK_MODE_FLOAT,    /* floating over it, moved and sized freely */
    UI_DOCK_MODE_WINDOW,   /* in a window of the system (UIDockWindowHost) */
    UI_DOCK_MODE_COUNT
};

class UIDockPanel : public UIWidget {
public:
    /* `id`: ASCII letters, digits, '.', '-' and '_'. `side`: left, right,
     * top or bottom. */
    UIDockPanel(const char *id, const char *label, UIDockSide side);

    const UIString      &id() const { return _id; }
    const UIHotkeyLabel &label() const { return _label; }
    /* The tab's text: the label without its hotkey mark. */
    const UIString      &title() const { return _label.text(); }
    UIDockSide           defaultSide() const { return _defaultSide; }

    /* A panel apart (set before adding it): placed in a group of its own beside the
     * documents, not as a tab of the group already on its side, and no other joins it (a
     * picture that must be seen beside the others: an emulator's screen). */
    void       setApart(bool apart) { _apart = apart; }
    bool       apart() const { return _apart; }

    /* Whether the default layout shows it (default: yes); one that does not is hidden until
     * shown (set before adding it): the debugger's panels until a session starts. */
    void       setShownByDefault(bool shown) { _shownByDefault = shown; }
    bool       shownByDefault() const { return _shownByDefault; }

    /* Default shortcut of the panel's command (set before adding it). */
    void       setShortcut(UIShortcut shortcut) { _shortcut = shortcut; }
    UIShortcut shortcut() const { return _shortcut; }
    /* Its command ("ui.panel.<id>"), empty until the area registers it. */
    UICommandId command() const { return _command; }

    /* Sets the content (owned; a replaced one is deleted). */
    void      setContent(UIWidget *content);
    UIWidget *content() const { return _content; }

    bool         hidden() const { return _hidden; }
    UIDockMode   mode() const { return _mode; }
    UIDockSide   anchor() const { return _anchor; }
    /* Its group; NULL while hidden in window mode. */
    UIDockGroup *group() const;

    /* Whether `id` can name a panel. */
    static bool validId(const char *id);

    virtual void layout();
    virtual void onFocusChanged(bool focused);
    virtual const UITheme *childTheme(const UITheme *theme, const UILook *look);

private:
    friend class UIDockArea;
    friend class UIDockLayout;

    UIString      _id;
    UIString      _marked;    /* the label with its '&' mark */
    UIHotkeyLabel _label;
    UIDockSide    _defaultSide;
    UIDockSide    _anchor;
    UIDockMode    _mode;
    UIShortcut    _shortcut;
    UIWidget     *_content;
    UICommandId   _command;   /* its command, once registered */
    bool          _hidden;
    bool          _apart;
    bool          _shownByDefault;
    UIRect        _floatFrame;  /* floating: the last frame (empty = none yet) */
    UISize        _windowSize;  /* window mode: the last client size (empty = none yet) */
    int           _dockedSize;  /* docked: its group's size across its side when it left
                                 * (0 = none yet), for when it comes back */
    UITheme       _contentTheme; /* what the content was last painted with */
};

#endif /* UI_DOCK_DOCK_PANEL_H */
