/*
 * ui/widgets/UIGrid.h - Lays out its children on a grid of rows and
 * columns (03 §8), with the look's standard gaps between them.
 *
 * Every column is as wide as the widest preferredSize() of its widgets,
 * every row as high as the highest; the gap between them is the look's
 * spacing of the grid's kind (UISpacing), so every dialog is spaced alike
 * in every style. A widget may span several rows or columns.
 *
 * Extra room goes to the rows and columns that stretch: those given a
 * stretch (setColumnStretch, setRowStretch), or else those holding a widget
 * that is expanding() that way, one share each. Too little room is taken
 * from the stretching ones first, down to their widgets' minimumSize(),
 * then from the others, down to theirs; minimumSize() is the grid's
 * measured with them.
 *
 * Inside its cell a widget is placed by its alignment on each axis. The
 * default (UI_ALIGN_AUTO) fills the cell along an axis where the widget is
 * expanding; otherwise the widget keeps its preferred size, at the left
 * of the cell, and at its top, except that something one line or one
 * field high (a label, a field, a check box) is centred down the cell, so
 * it lines up with a taller button beside it.
 *
 * Hidden widgets take no room; a row or column with nothing visible and
 * no stretch disappears, gaps included. With setUniform, the rows or the
 * columns holding widgets are all as large as the largest (a row of
 * buttons of equal width).
 *
 * Child order is the Tab order, so widgets are added in the order the
 * keyboard should visit them, wherever they are shown.
 *
 * Ownership: the grid owns its widgets. They leave it only by deleting
 * the grid (a widget removed from it another way would leave a dangling
 * cell).
 */
#ifndef UI_WIDGETS_GRID_H
#define UI_WIDGETS_GRID_H

#include "core/array.h"
#include "ui/UILook.h"

/* Where a widget goes inside its cell, on one axis. */
enum UIAlign {
    UI_ALIGN_AUTO,     /* fill if expanding that way, else start (see UIGrid) */
    UI_ALIGN_START,
    UI_ALIGN_CENTER,
    UI_ALIGN_END,
    UI_ALIGN_FILL
};

class UIGrid : public UIWidget {
public:
    explicit UIGrid(UISpacing gap = UI_SPACING_RELATED);
    virtual ~UIGrid();

    /* Adds `w` (owned) at (row, column), spanning rowSpan x columnSpan
     * cells. Returns `w`. */
    UIWidget *add(UIWidget *w, int row, int column, int rowSpan = 1, int columnSpan = 1,
                  UIAlign hAlign = UI_ALIGN_AUTO, UIAlign vAlign = UI_ALIGN_AUTO);
    /* A form row below the others: a label, its field, and optionally
     * something after the field (a button). Returns the row's index. */
    int addRow(UIWidget *label, UIWidget *field, UIWidget *after = NULL);

    /* The share of extra room of a column or row; -1 (the default) means
     * one share if it holds an expanding widget, none otherwise. A line
     * with a stretch and nothing in it is a spring. */
    void setColumnStretch(int column, int stretch);
    void setRowStretch(int row, int stretch);
    /* Lines along `o` (columns for UI_HORIZONTAL) that hold widgets get the
     * size of the largest. */
    void setUniform(UIOrientation o, bool uniform);

    int rowCount() const { return _lines[UI_VERTICAL].count; }
    int columnCount() const { return _lines[UI_HORIZONTAL].count; }

    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const;
    virtual void   layout();

private:
    struct Cell {
        UIWidget *w;
        int       start[2];   /* column, row (indexed by UIOrientation) */
        int       span[2];
        UIAlign   align[2];
    };
    /* The rows or the columns. */
    struct Lines {
        int  count;
        int *stretch;   /* setColumnStretch / setRowStretch; -1 = automatic */
        bool uniform;
    };
    /* One axis measured: per line, its size and whether it is shown. */
    struct Measure;

    UISpacing _gap;
    CoreArray _cells;      /* Cell */
    Lines     _lines[2];   /* by UIOrientation */

    void   growLines(UIOrientation o, int count);
    int    gapAlong(UIOrientation o) const;
    /* The lines' preferred sizes, or their least (`least`). */
    void   measure(UIOrientation o, Measure *m, bool least = false) const;
    void   share(UIOrientation o, int room, Measure *m, const Measure &least) const;
    int    placeInCell(UIAlign align, bool expands, UIOrientation o, int start, int cell,
                       int want, int *len) const;

    UIGrid(const UIGrid &);
    UIGrid &operator=(const UIGrid &);
};

#endif /* UI_WIDGETS_GRID_H */
