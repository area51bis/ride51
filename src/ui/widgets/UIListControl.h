/*
 * ui/widgets/UIListControl.h - Base of the controls that show a column of
 * rows, one of them selected, with a vertical scroll bar: UIListBox and
 * UITreeView. It keeps the behaviour they share; a subclass supplies the
 * rows (count, painting, type-ahead) and what activating a row does.
 *
 * Keyboard: Up/Down, PageUp/PageDown, Home/End move the selection; typing a
 * letter jumps to the next row starting with it; Enter activates the
 * selected row (when nothing handles it, Enter goes on to the window's
 * default button). Mouse: click selects (the right button too, then the
 * context menu opens on that row), dragging follows, double-click
 * activates, the wheel scrolls without changing the selection. Every
 * selection change made by the user sends UI_NOTIFY_CHANGED; setSelected
 * does not.
 *
 * Scrolling (UIScroller, D-039): the view is scrolled in units, so in the
 * modern look it slides (wheel, keys, the selection brought into view)
 * and rows may show in part at its edges; in the retro look it moves by
 * whole rows.
 *
 * Ownership: the control owns its scroll bar.
 */
#ifndef UI_WIDGETS_LIST_CONTROL_H
#define UI_WIDGETS_LIST_CONTROL_H

#include "ui/UIScroller.h"
#include "ui/UIStringList.h"
#include "ui/widgets/UIScrollBar.h"

class UIListControl : public UIWidget, private UIScrollerClient {
public:
    enum { MIN_CHARS = 8, MIN_ROWS = 3 };   /* minimumSize */
    virtual ~UIListControl();

    virtual int rowCount() const = 0;

    /* -1 = none. Setting it does not notify; it scrolls the row into view. */
    int  selected() const { return _selected; }
    void setSelected(int row);
    /* The first row shown (maybe in part), and scrolling there at once. */
    int  topItem() const;
    void setTopItem(int row);
    /* Rows shown whole at once. */
    int  visibleRows() const;
    /* The scroll position, in units. */
    UIScroller &scroller() { return _scroll; }
    /* Row under a local point, or -1. */
    int  itemAt(int x, int y) const;

    UIScrollBar *scrollBar() const { return _bar; }

    /* A frame around the rows (lists in dialogs and drop-downs; a list
     * that fills a panel goes without). Default: none. The retro look
     * draws no frame. */
    void setFramed(bool framed);
    bool framed() const { return _framed; }

    virtual void paint(UIPaintContext &ctx);
    virtual void layout();
    /* Room for its text size (default 20 x 5) of rows, the scroll bar and
     * the frame. */
    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const;
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual bool onNotify(const UINotification &n);
    virtual void convertUnits(const UIStyleChange &change);
    virtual void setScrollBarsWhenNeeded(bool whenNeeded);

protected:
    UIListControl();

    /* The rows changed: `selected` becomes the selection (-1 = none, no
     * notification), the view is re-clamped and repainted. */
    void rowsChanged(int selected);
    /* What the user's selection does: select, scroll into view, notify. */
    void choose(int row);
    /* The part of the control that shows the rows (local). */
    UIRect rowsRect() const;

    /* Paints row `row` in `r` (one line). */
    virtual void paintRow(UIPaintContext &ctx, const UIRect &r, int row) = 0;
    /* The text of a row (type-ahead looks at its first letter). */
    virtual const UIString &rowText(int row) const = 0;
    /* Enter or double-click on `row`. Returns whether it was handled.
     * Default: sends UI_NOTIFY_ACTIVATED. */
    virtual bool activateRow(int row);
    /* A press on `row` at x from the rows' left edge, after it was
     * selected. Returns true when
     * the subclass used it (e.g. a tree's expander), so it neither
     * activates nor starts a drag. Default: false. */
    virtual bool pressRow(int row, int x, int clicks);

private:
    int          _selected;
    bool         _dragging;
    bool         _framed;
    bool         _reveal;     /* bring the selection into view once laid out */
    bool         _barWhenNeeded;
    bool         _barShown;
    UIScrollBar *_bar;
    UIScroller   _scroll;     /* units from the first row's top */

    int  rowHeight() const;
    int  rowAt(int y) const;
    void reveal(bool smooth);
    void syncBar();
    virtual void scrollerMoved(UIScroller &scroller);
    static const UIString &textOf(int row, const void *self);
};

#endif /* UI_WIDGETS_LIST_CONTROL_H */
