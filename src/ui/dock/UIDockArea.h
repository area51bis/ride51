/*
 * ui/dock/UIDockArea.h - Panels the user organizes around the document
 * area, dragged and docked as in IntelliJ (spec §4.4; 03 §6; D-032,
 * D-033).
 *
 * The area fills the middle of the application's root. It holds:
 *   - the docked tree (UIDockNode): splits, tab groups of panels and the
 *     document area (the desktop of the application's windows), which is
 *     always there and absorbs changes of size: panels keep theirs;
 *   - floating panels: groups over the tree that look and behave like
 *     docked ones, moved and sized freely;
 *   - panels in windows of the system: a group filling the window, on a
 *     screen of its own that the application provides (UIDockWindowHost;
 *     without a host, window mode floats instead);
 *   - every panel, also hidden ones: a hidden panel keeps its place.
 * Everything is measured and drawn by the look, so the same code serves
 * both styles.
 *
 * What the user does (mouse, panel menu, commands ui.dock.*, see
 * UIDockCommands):
 *   - drag a tab or a floating panel by its row of tabs: the place it
 *     would go is shown (UIDockDrag);
 *   - move the bars between nodes, or stretch the active panel;
 *   - show and hide panels (ui.panel.<id>), hide them all and bring them
 *     back; maximize a group or the documents and restore;
 *   - switch a panel between docked, floating and in a window (from its
 *     panel menu, also inside the window);
 *   - jump to the last panel, back to the documents (Esc), to the next;
 *   - store the layout as the default one, restore it, keep named ones.
 *
 * Layouts (03 §6, 13 §1): writeLayout and readLayout save and load the
 * whole state by panel ids; UIDockLayout explains the format and repairs.
 *
 * Ownership: the area owns the tree, the floating groups, the panels
 * (through the groups that hold them) and the documents widget.
 * Thread-safety: UI thread only.
 */
#ifndef UI_DOCK_DOCK_AREA_H
#define UI_DOCK_DOCK_AREA_H

#include "core/json.h"
#include "ui/UIMenu.h"
#include "ui/dock/UIDockDocuments.h"
#include "ui/dock/UIDockGroup.h"
#include "ui/dock/UIDockSplit.h"
#include "ui/dock/UIDockWindowHost.h"

class UIDockCommands;
class UIDockDrag;
class UIDockDropMark;
class UIDockDragTab;

/* Where a dragged panel would go. */
struct UIDockDrop {
    enum Kind {
        NONE,     /* nowhere: dropping does nothing (a floating panel just moved) */
        EDGE,     /* along a whole edge of the docked tree (`side`) */
        NODE,     /* beside `node` (`side`), or into its tabs (UI_DOCK_CENTER,
                   * before tab `index`, -1 = last) */
        FLOAT     /* floating, with the frame `rect` */
    };
    Kind        kind;
    UIDockNode *node;
    UIDockSide  side;
    int         index;
    UIRect      rect;   /* the place shown while dragging, local to the area */
};

enum UIDockLayoutResult {
    UI_DOCK_LAYOUT_LOADED,     /* used as saved */
    UI_DOCK_LAYOUT_REPAIRED,   /* used after dropping or fixing parts (logged) */
    UI_DOCK_LAYOUT_DEFAULT     /* unusable: the default layout is used instead */
};

class UIDockArea : public UIWidget {
public:
    /* `documents` (owned) fills the document area. */
    explicit UIDockArea(UIWidget *documents);
    virtual ~UIDockArea();

    UIWidget        *documents() const { return _documents->content(); }
    UIDockDocuments *documentsNode() const { return _documents; }
    UIDockNode      *rootNode() const { return _root; }

    /* ---- Panels -------------------------------------------------------- */

    /* Adds `panel` (owned), docked where its default side says: as a tab
     * of the group already on that side of the documents, or in a new
     * group: along the whole edge at the bottom or top (IntelliJ's), beside
     * the documents at the left or right (above the bottom's). Its command
     * is registered if the area has a command table. */
    void         addPanel(UIDockPanel *panel);
    int          panelCount() const { return (int)_panels.count; }
    UIDockPanel *panel(int index) const;
    UIDockPanel *findPanel(const char *id) const;
    /* The panel that holds the command focus, or NULL. */
    UIDockPanel *activePanel() const;
    /* The panel that last had the focus (F12 goes back to it), or NULL. */
    UIDockPanel *lastPanel() const { return _lastPanel; }

    /* Shows the panel (in its place) and gives it the focus. */
    void showPanel(UIDockPanel *panel);
    /* Shows the panel in its place, as the current tab of its group, and
     * leaves the focus where it is (a build shows its output while the
     * user goes on typing). */
    void revealPanel(UIDockPanel *panel);
    /* Hides it; the focus, if it was inside, goes to the documents. */
    void hidePanel(UIDockPanel *panel);
    /* The panel's command: hides it when it has the focus, shows and
     * focuses it otherwise. */
    void togglePanel(UIDockPanel *panel);
    /* Hides every docked panel; again, shows them back. */
    void toggleHideAll();
    bool allHidden() const { return _hiddenAll.count > 0; }

    /* ---- Moving panels (each focuses the panel) ------------------------ */

    /* Docked (back on the side it was on), floating (over its place) or in
     * a window (without a window host: floating). */
    void setMode(UIDockPanel *panel, UIDockMode mode);
    /* Into a docked group, before tab `tab` (-1: last). */
    void moveToGroup(UIDockPanel *panel, UIDockGroup *group, int tab = -1);
    /* Beside a node of the docked tree (a group or the document area). */
    void dockBeside(UIDockPanel *panel, UIDockNode *node, UIDockSide side);
    /* Along a whole edge of the docked tree. */
    void dockAtEdge(UIDockPanel *panel, UIDockSide side);
    /* Floating with that frame (local). */
    void floatPanel(UIDockPanel *panel, const UIRect &frame);
    /* Every panel shown and docked where its default side says. */
    void resetLayout();

    /* ---- Maximize, sizes, focus ---------------------------------------- */

    /* Shows only `node` (a docked group or the document area) over the
     * whole tree; restore() shows everything again. Moving panels
     * restores first. */
    void        maximize(UIDockNode *node);
    void        restore();
    UIDockNode *maximized() const { return _maximized; }
    void        toggleMaximized(UIDockNode *node);
    /* The node the commands act on: the active panel's group, else the
     * document area. */
    UIDockNode *activeNode() const;
    /* Moves the nearest edge of the panel's docked group in `direction` by
     * one character or line of the look: the edge on that side if it has
     * one (it grows), else the opposite one (it shrinks). */
    bool        stretch(UIDockPanel *panel, UIDockSide direction);
    /* Shows the panel and makes its content at least `content` units where it can: a docked
     * group's edges move out (the panes beside it give their room down to their minimums),
     * a floating group grows inside the area; a window is the user's size. False if it could
     * not be made that large. */
    bool        fitPanel(UIDockPanel *panel, const UISize &content);
    /* The bar on `side` of a docked node (of the nearest split along that
     * side that has one): its split and bar index; false if that side of
     * the node is the edge of the area. */
    static bool edgeBar(const UIDockNode *node, UIDockSide side, UIDockSplit **split, int *bar);
    /* Whether a framed group starts right below a docked node along its
     * whole width (not the documents, which have no frame). */
    static bool framedBelow(const UIDockNode *node);
    /* Focus to the next (previous) shown group or the documents, in the
     * order they show, then the floating panels; around. */
    void        focusNext(bool forward);
    void        focusDocuments();
    /* Shows and focuses the panel. */
    void        activatePanel(UIDockPanel *panel);

    int          floatCount() const { return (int)_floats.count; }
    UIDockGroup *floatAt(int index) const;

    /* ---- Windows of the system ----------------------------------------- */

    /* Who opens the windows of window mode (the application; not owned).
     * Set before panels go to windows. */
    void              setWindowHost(UIDockWindowHost *host) { _host = host; }
    UIDockWindowHost *windowHost() const { return _host; }
    /* The groups in open windows. */
    int               windowCount() const { return (int)_windows.count; }
    UIDockGroup      *windowAt(int index) const;

    /* ---- Dragging (from the groups) ------------------------------------ */

    /* `grab`: where the pointer is in the panel's tab, which follows it. */
    bool       beginDrag(UIDockPanel *panel, UIPoint grab);
    void       dragTo(UIPoint screenPoint, uint32_t modifiers);
    /* Ends the drag: drops the panel where it would go, or cancels. */
    void       endDrag(UIPoint screenPoint, uint32_t modifiers, bool drop);
    bool       dragging() const;
    /* Where the dragged panel would go from a local point. */
    UIDockDrop dropAt(UIPoint local, uint32_t modifiers = 0) const;

    /* ---- Notifications from the groups --------------------------------- */

    void groupChanged(UIDockGroup *group);
    void groupActivated(UIDockGroup *group, bool active);
    /* Opens the panel menu (it acts on the active panel) at a local point
     * of `owner`. */
    bool openPanelMenu(UIWidget *owner, UIPoint at);
    /* Opens the list of `group`'s other panels with a tab (their commands) at a local point
     * of it: choosing one shows it. */
    bool openPanelList(UIDockGroup *group, UIPoint at);

    /* ---- Commands ------------------------------------------------------ */

    /* Registers the ui.dock.* commands and one ui.panel.<id> per panel
     * (now and when added). The table must outlive the area. */
    void            setCommands(UICommandTable *table);
    UICommandTable *commands() const { return _table; }
    /* A menu with one entry per panel (shows or hides it), owned by the
     * caller. */
    UIMenu         *createPanelsMenu(const char *label) const;
    /* The application's menu of panels and layouts (owned by the caller). */
    UIMenu         *createDockMenu(const char *label) const;
    /* The id of a panel's command ("ui.panel.<id>") into `out`. */
    static void     panelCommandId(const UIDockPanel *panel, CoreStrBuf *out);

    /* ---- Layouts (UIDockLayout) ---------------------------------------- */

    /* The whole state: the layout, the stored default and named layouts. */
    void               writeLayout(CoreJsonWriter *w) const;
    UIDockLayoutResult readLayout(const CoreJsonValue *doc);
    /* Checks the invariants (tests); the first broken one goes to `why`. */
    bool               checkLayout(CoreStrBuf *why) const;

    /* The current layout becomes the one ui.dock.restoreDefault restores. */
    void storeDefaultLayout();
    /* The stored default layout, else every panel at its default side. */
    void restoreDefaultLayout();
    bool hasStoredDefault() const { return !_defaultLayout.empty(); }
    /* Named layouts: saved (replacing one of the same name), applied,
     * deleted. */
    void            saveNamedLayout(const char *name);
    int             namedLayoutCount() const { return (int)_named.count; }
    const UIString &namedLayoutName(int index) const;
    bool            applyNamedLayout(int index);
    void            deleteNamedLayout(int index);

    virtual void layout();
    /* Converts the panels not in the tree (hidden ones) and the floating
     * frames too. The stored default and named layouts say their unit and
     * are converted when applied (UIDockLayout). */
    virtual void convertUnits(const UIStyleChange &change);
    virtual bool onKey(const UIKeyEvent &e);

private:
    friend class UIDockLayout;
    friend class UIDockDrag;

    /* Tree surgery moves widgets between parents, which takes the focus
     * from them. A Change keeps it: the widget that had it gets it back
     * when the change ends, if it is still on screen and nothing else
     * took the focus meanwhile. */
    class Change {
    public:
        explicit Change(UIDockArea *area);
        ~Change();

    private:
        UIDockArea *_area;
        UIWidget   *_focus;
    };

    struct NamedLayout {
        UIString name;
        UIString json;
    };

    UIDockDocuments *_documents;
    UIDockNode      *_root;
    CoreArray        _panels;      /* UIDockPanel* */
    CoreArray        _floats;      /* UIDockGroup*, bottom to top */
    CoreArray        _windows;     /* UIDockGroup*: in open windows */
    UIDockWindowHost *_host;
    CoreArray        _hiddenAll;   /* UIDockPanel*: hidden by toggleHideAll */
    UIDockNode      *_maximized;
    UIDockPanel     *_lastPanel;
    UIDockDropMark  *_mark;
    UIDockDragTab   *_dragTab;   /* the dragged panel's tab, at the pointer */
    UIPoint          _grab;
    UIDockDrag      *_drag;
    UICommandTable  *_table;
    UIDockCommands  *_handler;
    UIString         _defaultLayout;   /* JSON of the stored default, or empty */
    CoreArray        _named;           /* NamedLayout* */

    /* Tree surgery. */
    void setRootNode(UIDockNode *node);
    void replaceNode(UIDockNode *old, UIDockNode *node);
    void insertBeside(UIDockNode *target, UIDockSide side, UIDockNode *node, int size);
    void insertAtEdge(UIDockNode *node, UIDockSide side, int size);
    void removeNode(UIDockNode *node);
    void collapse(UIDockSplit *split);
    void flatten(UIDockSplit *split);
    void dropGroup(UIDockGroup *group);
    void discard(UIWidget *w);
    /* Takes the panel out of wherever it is (its group may go). */
    void detachPanel(UIDockPanel *panel);
    /* Puts a detached panel where its mode says. */
    void place(UIDockPanel *panel);
    /* Takes every panel out and empties the tree (documents only). */
    void clearLayout();
    UIDockGroup *sideGroup(UIDockSide side, const UIDockPanel *except) const;
    void placeAtSide(UIDockPanel *panel, UIDockSide side);
    UIDockGroup *addFloat(UIDockPanel *panel, const UIRect &frame);
    /* Window mode: a window for the panel (none while it is hidden). */
    void addWindow(UIDockPanel *panel);
    /* Window mode: shown panels get their windows, hidden ones close them. */
    void refreshWindows();
    /* Takes the panels out of their windows and closes them all. */
    void releaseWindows();
    /* The screen of `w` becomes the active one (its window to the front). */
    void activateScreenOf(const UIWidget *w);
    void restack();
    /* The drop mark at `r` (local), or hidden with NULL. */
    void showMark(const UIRect *r);
    void serialize(CoreStrBuf *out) const;
    bool applyLayoutText(const UIString &json);

    /* After any change: current tabs, what shows, stretch panes, sides,
     * layout. */
    void refresh();
    bool refreshNode(UIDockNode *node);
    void refreshSides();
    void focusPanel(UIDockPanel *panel);
    /* The current tab of its group, the group raised if it floats. */
    void bringForward(UIDockPanel *panel);
    void focusTargets(UIDockNode *node, CoreArray *out) const;
    void registerCommand(UIDockPanel *panel);

    /* Geometry. */
    UIRect      nodeRect(const UIWidget *node) const;    /* local to the area */
    int         defaultSize(UIOrientation o) const;
    int         minimum(UIOrientation o) const;          /* of a node along a split */
    int         extent(const UIWidget *w, UIOrientation o) const;
    UIDockSide  sideOf(const UIDockGroup *group) const;
    UIRect      defaultFloatFrame(const UIDockPanel *panel) const;
    UISize      defaultWindowSize() const;
    UISize      titleKeep() const;
};

#endif /* UI_DOCK_DOCK_AREA_H */
