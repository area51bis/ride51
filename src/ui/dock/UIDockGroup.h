/*
 * ui/dock/UIDockGroup.h - A tab group of panels (03 §6), docked in the
 * tree, floating over it, or filling a window of the system. All look the
 * same (UILook::paintDockGroup):
 * a frame whose top row has the tabs (one per panel that is not hidden)
 * and two buttons, the panel menu [≡] and hide [■]. A floating group
 * holds one panel.
 *
 * When the tabs do not all fit, a list button [▼] left of the menu one
 * lists the group's panels to choose one (Android Studio's).
 *
 * Mouse: click a tab to show its panel (and focus it); drag a tab, or the
 * empty part of the row, to move the panel: along the row it reorders the
 * tabs, elsewhere the dock area shows where it would go (Esc cancels). The
 * frame of a docked group moves the bar beside it (UIDockArea::edgeBar):
 * its side and bottom edges, and the empty part of the row when there is
 * a bar above (then the tabs alone move the panel). This is how bars are
 * moved where the look gives them no room (retro). With a framed group
 * right below (UIDockArea::framedBelow) a docked group may have no bottom
 * edge (UIDockGroupView::openBottom: the modern look's choice). A
 * floating group moves with the pointer while dragged (dropped where
 * nothing is shown, it has just moved; Ctrl held: only move) and resizes
 * from its side and bottom edges; Esc puts it back. Double-click the row
 * to maximize or restore a docked group. The right button on the row and
 * the [≡] button open the panel menu. Keyboard: Ctrl+PageDown and
 * Ctrl+PageUp choose the next and previous tab from inside the panel;
 * Shift+F10 or the Menu key, when the focused control has no context menu
 * of its own, open the panel menu.
 *
 * The group shows itself active while the focus is inside it.
 *
 * Ownership: the group owns its panels (children); the dock area moves
 * panels between groups and creates and destroys the groups.
 */
#ifndef UI_DOCK_DOCK_GROUP_H
#define UI_DOCK_DOCK_GROUP_H

#include "core/array.h"
#include "ui/UIFrameDrag.h"
#include "ui/UITabStrip.h"
#include "ui/dock/UIDockPanel.h"

class UIDockArea;

class UIDockGroup : public UIDockNode {
public:
    enum Placement { DOCKED, FLOATING, WINDOW };

    explicit UIDockGroup(UIDockArea *area, Placement placement = DOCKED);
    virtual ~UIDockGroup();

    UIDockArea *area() const { return _area; }
    Placement   placement() const { return _placement; }
    bool        docked() const { return _placement == DOCKED; }
    bool        floating() const { return _placement == FLOATING; }

    int          panelCount() const { return (int)_panels.count; }
    UIDockPanel *panel(int index) const;
    int          indexOf(const UIDockPanel *panel) const;
    /* Panels that are not hidden (those with a tab). */
    int          visibleCount() const;

    /* Adds `panel` (owned) at `index`; the first one becomes current. */
    void insertPanel(int index, UIDockPanel *panel);
    void addPanel(UIDockPanel *panel) { insertPanel(panelCount(), panel); }
    /* Puts `panel` before the tab now at `tab` (counting tabs only; the
     * tab count puts it last), adding it if it is not in the group. */
    void placePanel(UIDockPanel *panel, int tab);
    /* Detaches `panel` and gives it back to the caller. */
    void takePanel(UIDockPanel *panel);

    UIDockPanel *current() const { return _current; }
    void         setCurrent(UIDockPanel *panel);
    /* After panels were hidden or shown: keeps a current panel with a tab. */
    void         refreshCurrent();
    /* Next or previous panel with a tab (wrapping around), or NULL. */
    UIDockPanel *cycle(int dir) const;
    /* The tab index of a panel (-1: hidden or not here). */
    int          tabIndex(const UIDockPanel *panel) const;

    void setMaximized(bool maximized);
    bool active() const { return _active; }

    /* Panel whose tab is at a local point, or NULL. */
    UIDockPanel *tabAt(int x, int y) const;
    /* Where a panel's tab is in the row (local; empty: not shown). */
    UIRect       tabRect(const UIDockPanel *panel) const;
    /* Whether the tabs do not all fit: the list button shows. */
    bool         listed() const;
    /* Where a tab dropped at local `x` goes (a tab index), and the local x
     * of the gap it would fill. */
    int          insertionAt(int x, int *gapX) const;
    /* The row of tabs and the area of the current panel (local). */
    UIRect       stripRect() const;
    UIRect       clientRect() const;

    virtual bool hasVisibleContent() const { return visibleCount() > 0; }
    virtual void paint(UIPaintContext &ctx);
    virtual void layout();
    virtual PlatCursor cursorAt(int x, int y) const;
    virtual bool onMouse(const UIMouseEvent &e);
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onContextMenu(int x, int y, bool keyboard);
    virtual UIPoint contextMenuPoint() const;
    /* Where the panel menu opens: below its button. */
    UIPoint menuPoint() const;
    /* Below a button of the row (UI_DOCK_PART_MENU, _LIST). */
    UIPoint buttonPoint(UIDockPart part) const;
    virtual void onFocusWithinChanged(bool inside);

private:
    enum Press { PRESS_NONE, PRESS_TAB, PRESS_DRAG, PRESS_FRAME, PRESS_BUTTON, PRESS_EDGE };

    UIDockArea  *_area;
    Placement    _placement;
    CoreArray    _panels;    /* UIDockPanel* */
    UIDockPanel *_current;
    UITabStrip   _strip;
    bool         _maximized;
    bool         _active;
    Press        _press;
    UIPoint      _pressPoint;   /* local */
    UIDockPanel *_pressPanel;
    UIDockPart   _button;
    bool         _buttonInside;
    UIFrameDrag  _frameDrag;    /* floating: moving or resizing */
    UIDockSide   _edgeSide;     /* docked: the edge that moves a bar */
    int          _edgeAt;       /* where the bar is, in screen units along it */

    UIDockGroupView view() const;
    UIDockPart      partAt(int x, int y) const;
    unsigned        resizeEdgesAt(int x, int y) const;
    /* Docked: the side whose bar the frame moves from a local point. */
    bool            edgeAt(int x, int y, UIDockSide *side) const;
    /* Moves the bar of _edgeSide to the pointer (screen units). */
    void            dragEdge(UIPoint at);
    /* The panels with a tab and their widths (delete[] both); their count. */
    int  tabs(UIDockPanel ***panels, int **widths) const;
    void keepCurrentShown();
    void choose(UIDockPanel *panel);
    void endPress();
    /* Floating: the frame follows the pointer (parent units). */
    void dragFrame(UIPoint inParent);
    void cancelFrameDrag();
};

#endif /* UI_DOCK_DOCK_GROUP_H */
