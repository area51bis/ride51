/*
 * ui/widgets/UISplitter.h - Panes in a row or a column with movable bars
 * between them (spec §4.3 Splitter; the docking tree's splits, 03 §6).
 *
 * UI_HORIZONTAL puts the panes side by side (the bars are columns),
 * UI_VERTICAL one above the other (the bars are rows). Each pane has a
 * size in units along the split and a minimum size; a bar lies between
 * every two panes that are shown.
 *
 * Fitting: each pane keeps the size it was given (or the user dragged it
 * to); the sizes shown are fitted from them to the length. The difference
 * goes to the stretch pane (default: the last one), or with no stretch
 * pane (-1) is shared in proportion to the sizes. Minimum sizes are kept
 * by taking room from the stretch pane first, then from the last panes
 * backwards; when there is no room for all of them, the last panes get
 * cut. Since the sizes given are kept, a splitter made small and then big
 * again shows what it showed before. paneSize() is the size shown once
 * the splitter has a length, the size given before.
 *
 * Shown panes: a pane can be hidden (setPaneShown) and keeps its size for
 * when it is shown again; with a solo pane (setSolo) only that one is
 * shown, filling the splitter (maximized dock panels). The splitter owns
 * the visibility of its panes and bars: callers do not call setVisible on
 * them.
 *
 * Moving a bar changes only the two panes it separates. The bars are
 * children between the panes, so Tab reaches them in order: pane, bar,
 * pane… With the focus, the arrow keys along the split move a bar by one
 * character or line of the look (Ctrl: by five), Home and End to its
 * limits. The mouse drags them. Every move made by the user sends
 * UI_NOTIFY_CHANGED; the programmatic setters do not.
 * setBarFocusable(false) leaves the bars to the mouse.
 *
 * Two-pane conveniences: setPanes, position (the size of the first pane),
 * setMinimumSizes.
 *
 * Ownership: the splitter owns its panes and bars.
 */
#ifndef UI_WIDGETS_SPLITTER_H
#define UI_WIDGETS_SPLITTER_H

#include "core/array.h"
#include "ui/UILook.h"

class UISplitterBar;

class UISplitter : public UIWidget {
public:
    explicit UISplitter(UIOrientation orientation);
    virtual ~UISplitter();

    UIOrientation orientation() const { return _orientation; }

    /* ---- Panes --------------------------------------------------------- */

    int       paneCount() const { return (int)_panes.count; }
    UIWidget *pane(int index) const;
    /* Index of a pane, or -1. */
    int       indexOf(const UIWidget *pane) const;
    /* Inserts `pane` (owned) at `index` (0..paneCount) with a size in units. */
    void      insertPane(int index, UIWidget *pane, int size);
    void      addPane(UIWidget *pane, int size) { insertPane(paneCount(), pane, size); }
    /* Detaches pane `index` and gives it back to the caller. */
    UIWidget *takePane(int index);
    /* Puts `pane` (owned) in the place of pane `index`, with its size, and
     * gives the old one back to the caller. */
    UIWidget *replacePane(int index, UIWidget *pane);

    int  paneSize(int index) const;
    void setPaneSize(int index, int size);
    void setMinimumSize(int index, int size);
    /* The pane that absorbs changes of length (-1: shared in proportion). */
    void setStretchPane(int index);
    int  stretchPane() const;
    void setPaneShown(int index, bool shown);
    bool paneShown(int index) const;
    /* Shows only pane `index`, over the whole splitter (-1: all again). */
    void setSolo(int index);
    int  solo() const { return _solo; }

    /* Bar `index` lies before pane `index` (1..paneCount-1). */
    UIWidget *bar(int index = 1) const;
    void setBarFocusable(bool focusable);
    /* Quiet bars (between dock panels) are as thick as the look makes
     * them (UILook::splitterThickness): in the retro look they take no
     * room and the panels' frames move them instead. */
    void setQuietBars(bool quiet);
    /* Lined bars (UISections) are a line between sections in the panel's frame colour. */
    void setLinedBars(bool lined);
    /* Moves bar `index` as the user does (clamped by the minimum sizes of
     * the panes at both sides; notifies); the distance it moved. */
    int  moveBar(int index, int delta);
    /* Makes shown pane `index` up to `delta` larger, as the user would by moving bars: the
     * room comes from the stretch pane first, then from the nearest panes outward, each
     * down to its minimum (notifies); how much it grew. */
    int  growPane(int index, int delta);

    /* ---- Two panes ----------------------------------------------------- */

    /* Replaces every pane by these two (owned; replaced ones are deleted;
     * NULL leaves a side out). */
    void      setPanes(UIWidget *first, UIWidget *second);
    UIWidget *first() const { return paneCount() > 0 ? pane(0) : NULL; }
    UIWidget *second() const { return paneCount() > 1 ? pane(1) : NULL; }
    /* Size of the first pane, in units (fitted to the limits). */
    void setPosition(int position) { setPaneSize(0, position); }
    int  position() const { return paneSize(0); }
    void setMinimumSizes(int first, int second);

    virtual void layout();
    /* Converts the pane sizes too. */
    virtual void convertUnits(const UIStyleChange &change);

private:
    friend class UISplitterBar;

    struct Pane {
        UIWidget      *widget;
        UISplitterBar *bar;    /* before this pane; NULL for the first */
        int            size;   /* given */
        int            shown;  /* fitted to the length */
        int            min;
        bool           visible;   /* not hidden by setPaneShown */
    };

    UIOrientation _orientation;
    CoreArray     _panes;     /* Pane */
    int           _stretch;   /* pane index, -1 = proportional, STRETCH_LAST */
    int           _solo;
    bool          _barsFocusable;
    bool          _quietBars;
    bool          _linedBars;

    enum { STRETCH_LAST = 0x7FFFFFFF };

    Pane &at(int index) const { return *CORE_ARRAY_AT(&_panes, Pane, (size_t)index); }
    bool visiblePane(int index) const;
    /* The shown pane before `index`, or -1. */
    int  previousVisible(int index) const;
    int  length() const;
    int  thickness() const;
    /* Fits the shown sizes of the visible panes to the length. */
    bool fit();
    void takeRoom(int need, int except);
    void relinkChildren();
};

#endif /* UI_WIDGETS_SPLITTER_H */
