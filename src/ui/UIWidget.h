/*
 * ui/UIWidget.h - Base class of every visual component (03 §8).
 *
 * Tree: children form an intrusive list owned by the parent. Deleting a
 * widget deletes its subtree. List order is both the painting order
 * (first = bottom) and the default tab order.
 *
 * Geometry: rect() is in units of the active style, relative to the parent.
 * A widget paints at (0, 0) of its own area; the painter clips it there.
 *
 * Events: the virtual handlers return true when they handle the event.
 * Unhandled keys, text and mouse events bubble to the parent.
 *
 * Notifications: a control tells its ancestors about what happened (button
 * pressed, value changed, item activated) with notify(); they bubble up
 * through onNotify() until one handles them. A button's command that no
 * ancestor handles runs through the screen's command table, so the same
 * button works in a dialog (which ends on OK) and in a toolbar (which runs
 * an application command).
 *
 * Hotkeys: a control may own a hotkey letter (from its "&Label"). Alt+letter
 * anywhere in a window, or the plain letter when the focused control does
 * not take text, calls activateHotkey() on the matching control.
 *
 * Focus commands (UIFocusCommands): Cut, Copy, Paste and the like are asked
 * of the focused widget and then of its ancestors (focusCommandState,
 * runFocusCommand).
 *
 * Context menus: a right-button press nobody handled, Shift+F10 or the
 * Menu key call onContextMenu() on the widget (pointer or focus) and then
 * on its ancestors until one opens a menu (UIPopupMenu).
 *
 * Tooltips: a widget gives the text to show when the pointer rests on it
 * (setTooltip, or tooltipAt for one per part; tooltipContentAt for code
 * and its documentation); UITooltips shows it.
 *
 * Thread-safety: UI thread only.
 */
#ifndef UI_WIDGET_H
#define UI_WIDGET_H

#include "ui/UIPainter.h"
#include "ui/UICommandTable.h"
#include "ui/UIEvent.h"
#include "ui/UIGeometry.h"
#include "ui/UIString.h"
#include "ui/UITheme.h"

class UILook;
class UIScreen;
class UIWidget;
class UITooltipContent;

enum UINotifyKind {
    UI_NOTIFY_COMMAND,     /* a button was pressed; `command` is its id */
    UI_NOTIFY_CHANGED,     /* the value changed (text, check, selection, scroll) */
    UI_NOTIFY_ACTIVATED,   /* an item was chosen (Enter, double-click) */
    UI_NOTIFY_RESIZED      /* what it shows changed its preferred size (a tree's rows) */
};

struct UINotification {
    UIWidget    *source;
    UINotifyKind kind;
    UICommandId  command;   /* UI_NOTIFY_COMMAND only; empty otherwise */
};

/* Everything a widget needs while painting. New members can be added
 * without changing paint() signatures. */
/* A change of style: lengths convert by `units`; `from` and `to` are the
 * old and new looks (for metrics such as shadow sizes). */
struct UIStyleChange {
    UIUnitConversion units;
    const UILook    *from;
    const UILook    *to;

    UIStyleChange(const UIUnitConversion &u, const UILook *f, const UILook *t)
        : units(u), from(f), to(t)
    {
    }
};

struct UIPaintContext {
    UIPainter     *painter;
    const UITheme *theme;
    const UILook  *look;
};

class UIWidget {
public:
    UIWidget();
    virtual ~UIWidget();

    /* ---- Tree ---------------------------------------------------------- */

    /* Appends `child` (top of the painting order) and takes ownership. */
    void addChild(UIWidget *child);
    /* Detaches `child` and gives ownership back to the caller. */
    void removeChild(UIWidget *child);
    /* Moves `child` to the top of the painting order (e.g. window raise). */
    void raiseChild(UIWidget *child);
    /* Moves `child` to the bottom of the painting order. */
    void lowerChild(UIWidget *child);

    UIWidget *parent() const { return _parent; }
    UIWidget *firstChild() const { return _firstChild; }
    UIWidget *lastChild() const { return _lastChild; }
    UIWidget *nextSibling() const { return _next; }
    UIWidget *prevSibling() const { return _prev; }
    bool      isAncestorOf(const UIWidget *w) const;

    /* The screen hosting this widget, or NULL when detached. */
    UIScreen *screen() const;
    /* The active style's look, or NULL when detached. */
    const UILook *look() const;

    /* ---- Geometry ------------------------------------------------------ */

    const UIRect &rect() const { return _rect; }
    void setRect(const UIRect &r);
    UISize size() const { return UISize(_rect.w, _rect.h); }
    UIRect localRect() const { return UIRect(0, 0, _rect.w, _rect.h); }

    /* Position of the widget's origin in screen units. */
    UIPoint screenOrigin() const;

    /* Topmost visible child containing the local point, or NULL. */
    UIWidget *childAt(int x, int y) const;

    /* Whether a local point belongs to the widget for mouse purposes (e.g. a
     * window's shadow does not). Default: the whole rectangle. */
    virtual bool containsPoint(int x, int y) const;

    /* ---- State --------------------------------------------------------- */

    bool visible() const { return _visible; }
    void setVisible(bool visible);
    /* Visible and every ancestor visible. */
    bool visibleOnScreen() const;

    bool enabled() const { return _enabled; }
    void setEnabled(bool enabled);
    /* Enabled and every ancestor enabled. */
    bool effectivelyEnabled() const;

    bool focusable() const { return _focusable; }
    void setFocusable(bool focusable) { _focusable = focusable; }
    /* Tab navigation stays inside the nearest focus scope (window, dialog). */
    bool isFocusScope() const { return _focusScope; }
    void setFocusScope(bool scope) { _focusScope = scope; }
    /* A transient overlay (menus, drop-down lists): the focus going into it
     * does not take the activation from windows and panels. */
    bool isTransient() const { return _transient; }
    void setTransient(bool transient) { _transient = transient; }
    /* Pressing the mouse anywhere inside raises this widget within its parent. */
    bool raisesOnClick() const { return _raiseOnClick; }
    void setRaisesOnClick(bool raise) { _raiseOnClick = raise; }

    bool hasFocus() const;
    bool hovered() const;
    /* Gives keyboard focus to this widget if it can take it. */
    bool setFocus();

    /* ---- Painting ------------------------------------------------------ */

    void invalidate();
    void invalidateRect(const UIRect &local);

    virtual void paint(UIPaintContext &ctx);

    /* ---- Layout -------------------------------------------------------- */

    /* Called after the size changed, and on the whole subtree when it joins
     * a screen (the look's metrics are known only then): arrange the
     * children. Must be safe to call again with the same size. */
    virtual void layout();
    /* layout() on this widget, then on its descendants. */
    void layoutSubtree();
    /* The size the widget wants: what layouts (UIGrid, UIBox, UIDialog)
     * give it before sharing out extra room. Measured with the look's
     * metrics; default: the current size. */
    virtual UISize preferredSize() const;
    /* The least size it still works in, when its window is made smaller than it prefers:
     * a list a few rows, a field a few characters. Default: its preferred size. */
    virtual UISize minimumSize() const;
    /* Whether the widget makes use of more room than it prefers along a
     * row (UI_HORIZONTAL: fields, lists) or a column (lists, text areas):
     * layouts give their extra room to such widgets and stretch them
     * across. Default: no. */
    virtual bool expanding(UIOrientation o) const;
    /* For widgets measured by their text (fields, lists, trees, text
     * areas): the room they want, in characters and lines of the look's
     * text, so it means the same in every style; 0 keeps the widget's own
     * default for that axis. */
    void   setTextSize(int columns, int lines);
    /* The text size set, with `fallback`'s value for an axis left at 0. */
    UISize textSize(const UISize &fallback) const;
    /* The style changed (UIScreen::setStyle; the screen already has the new
     * look): converts the geometry this widget keeps in units (its
     * rectangle; overrides add what else they keep, such as sizes to
     * restore), then its children's. The screen lays everything out
     * afterwards. */
    virtual void convertUnits(const UIStyleChange &change);
    /* Scroll bars only while the content does not fit (dock panels ask it
     * of what they show): lists and text areas take it, other widgets
     * pass it on to their children. Default: always shown. */
    virtual void setScrollBarsWhenNeeded(bool whenNeeded);
    /* The theme this widget's children are painted with (UIScreen):
     * `theme` itself unless a widget gives them another (dock panels). */
    virtual const UITheme *childTheme(const UITheme *theme, const UILook *look);

    /* ---- Events -------------------------------------------------------- */

    virtual bool onKey(const UIKeyEvent &e);
    /* A key released; delivered like onKey, without shortcuts. */
    virtual bool onKeyUp(const UIKeyEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual void onFocusChanged(bool focused);
    /* Focus entered (true) or left (false) this widget's subtree, the widget
     * itself included. Windows use it to show themselves active. */
    virtual void onFocusWithinChanged(bool inside);

    /* A descendant's notification; return true to stop it here. */
    virtual bool onNotify(const UINotification &n);

    /* ---- Hotkeys and default action ----------------------------------- */

    /* The control's hotkey (UIHotkeyLabel::fold), 0 = none. */
    virtual uint32_t hotkey() const;
    /* Whether Enter, unhandled by the focused control, activates this one
     * (the default button of a dialog). */
    virtual bool isDefaultAction() const;
    /* Whether it is a dialog's face, whose colours the controls on it take (DIALOG_*, LABEL_*);
     * elsewhere (a panel, a window) they take the window's. Default: false (UIDialog: true). */
    virtual bool isDialogFace() const { return false; }
    /* Whether it lies on a dialog's face (itself or an ancestor is one). */
    bool         onDialog() const;
    /* What its hotkey (or Enter, for the default action) does: focus, press,
     * toggle… Default: take the focus. */
    virtual void activate();
    /* Controls with several hotkeys (the tabs of a tab control) override
     * these two; the others just give hotkey(). Default: hotkey() == cp,
     * and activate(). `cp` is folded. */
    virtual bool hasHotkey(uint32_t cp) const;
    virtual void activateHotkey(uint32_t cp);

    /* First visible, enabled widget of this widget's focus scope (itself
     * included, nested focus scopes excluded) for which `match` is true. */
    typedef bool (*Match)(const UIWidget *w, const void *user);
    UIWidget *findInScope(Match match, const void *user);
    UIWidget *findHotkey(uint32_t cp);
    UIWidget *findDefaultAction();

    /* ---- Focus commands, context menus, tooltips ----------------------- */

    /* Whether this widget does the focus command `id` (UIFocusCommands);
     * if it does, *enabled says whether it can now. Default: false. */
    virtual bool focusCommandState(UICommandId id, bool *enabled) const;
    /* Runs a focus command it said was enabled. Default: nothing. */
    virtual void runFocusCommand(UICommandId id);

    /* Opens a context menu for the local point (x, y), from the mouse or,
     * with `keyboard`, from Shift+F10 / the Menu key (then (x, y) is a
     * point the widget chose, e.g. its cursor). Returns whether it opened
     * one; otherwise the request goes on to the parent. Default: false. */
    virtual bool onContextMenu(int x, int y, bool keyboard);
    /* Where a keyboard context menu opens (local). Default: (0, 1), under
     * the widget's top-left corner. */
    virtual UIPoint contextMenuPoint() const;

    /* The mouse cursor over the local point (x, y), also while the widget
     * holds the mouse: moving and resizing show it. Default: the arrow. */
    virtual PlatCursor cursorAt(int x, int y) const;

    /* For widgets registered with UIScreen::watchCommands: check whether
     * the commands they show changed state, and invalidate if so. */
    virtual void refreshCommandState();

    void setTooltip(const char *utf8);
    const UIString &tooltip() const { return _tooltip; }
    /* The tooltip for the local point (x, y): sets *out and returns true,
     * or false for none. The part of the widget it belongs to goes in
     * *area (local), so the tooltip hides when the pointer leaves it.
     * Default: tooltip() over the whole widget. */
    virtual bool tooltipAt(int x, int y, UIString *out, UIRect *area) const;
    /* The same with code, documentation and a footer (UITooltipContent);
     * default: tooltipAt's text. */
    virtual bool tooltipContentAt(int x, int y, UITooltipContent *out, UIRect *area) const;
    /* A tooltip the pointer can go into (a value to inspect, IntelliJ's debugger's): a
     * widget (the caller owns it) shown in a tooltip's box above `below` (may be left
     * empty: the documentation), for the part `area` (local). Asked before
     * tooltipContentAt. Default: none. */
    virtual UIWidget *tooltipPopupAt(int x, int y, UITooltipContent *below, UIRect *area) const;

protected:
    /* Sends a notification from this widget to its ancestors. A command no
     * ancestor handles runs through the screen's command table. Returns
     * whether someone handled it. */
    bool notify(UINotifyKind kind, UICommandId command = UICommandId());

private:
    friend class UIScreen;

    UIWidget *_parent;
    UIWidget *_firstChild;
    UIWidget *_lastChild;
    UIWidget *_next;
    UIWidget *_prev;
    UIScreen *_screen;          /* set on the root widget only */
    UIRect    _rect;
    UISize    _textSize;        /* setTextSize, in characters and lines */
    bool      _visible;
    bool      _enabled;
    bool      _focusable;
    bool      _focusScope;
    bool      _raiseOnClick;
    bool      _transient;
    UIString  _tooltip;

    void linkLast(UIWidget *child);
    void unlink(UIWidget *child);

    UIWidget(const UIWidget &);
    UIWidget &operator=(const UIWidget &);
};

#endif /* UI_WIDGET_H */
