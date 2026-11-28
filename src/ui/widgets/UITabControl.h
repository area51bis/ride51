/*
 * ui/widgets/UITabControl.h - Pages of controls behind a row of tabs
 * (spec §4.3); one page shows at a time.
 *
 * The tab strip is a Tab stop of its own; Tab then goes on into the
 * current page. Keyboard on the strip: Left/Right, Home/End choose a tab,
 * Down enters the page. From anywhere inside: Ctrl+Tab / Ctrl+PageDown
 * choose the next tab, Ctrl+Shift+Tab / Ctrl+PageUp the previous one
 * (both wrap around), and the tab hotkeys ("&General": Alt+G, or G while
 * the focus is on a control that does not take text) choose a tab and
 * focus the strip. Mouse: click a tab; the ◄ ► marks shown when tabs do
 * not fit choose the previous or next tab. Every change of tab made by
 * the user sends UI_NOTIFY_CHANGED; setCurrent does not.
 *
 * When the current page loses the focus because another tab is chosen,
 * the focus goes to the strip.
 *
 * Limits: tabs cannot be removed, disabled or reordered; tab hotkeys take
 * precedence over hotkeys of controls inside the pages.
 * Ownership: the control owns its pages and tab labels.
 */
#ifndef UI_WIDGETS_TAB_CONTROL_H
#define UI_WIDGETS_TAB_CONTROL_H

#include "core/array.h"
#include "ui/UIHotkeyLabel.h"
#include "ui/UITabStrip.h"
#include "ui/UIWidget.h"

class UITabControl : public UIWidget {
public:
    UITabControl();
    virtual ~UITabControl();

    /* Adds a tab "&Label" that shows `page` (taking ownership of it) and
     * returns its index. The first tab added becomes the current one. */
    int addTab(const char *label, UIWidget *page);
    int count() const { return (int)_tabs.count; }
    UIWidget            *page(int index) const;
    const UIHotkeyLabel &tabLabel(int index) const;

    int  current() const { return _current; }
    /* Shows tab `index`. Not notified. */
    void setCurrent(int index);
    /* What the user's choice does: show it, notify. */
    void choose(int index);

    /* Tab under a local point, or -1. */
    int    tabAt(int x, int y) const;
    /* Where the pages go (local). */
    UIRect pageRect() const;
    /* First tab shown in the strip (earlier ones do not fit). */
    int    firstShown() const { return _strip.first(); }

    virtual void paint(UIPaintContext &ctx);
    virtual void layout();
    /* The largest page's preferred size inside the strip and frame, at
     * least as wide as all the tabs. */
    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const;
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual bool hasHotkey(uint32_t cp) const;
    virtual void activateHotkey(uint32_t cp);

private:
    struct Tab {
        UIHotkeyLabel *label;
        UIWidget      *page;
    };

    CoreArray  _tabs;      /* Tab */
    int        _current;
    UITabStrip _strip;

    const Tab &tab(int index) const { return *CORE_ARRAY_AT(&_tabs, Tab, (size_t)index); }
    /* The tab widths (owned by the caller: delete[]) and the room for
     * them; NULL without a look. */
    int *tabWidths(int *room) const;
    int  lastShown() const;
    void keepCurrentShown();
    /* Next or previous tab, wrapping around. */
    void cycle(int dir);
};

#endif /* UI_WIDGETS_TAB_CONTROL_H */
