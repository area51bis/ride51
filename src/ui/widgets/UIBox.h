/*
 * ui/widgets/UIBox.h - A row or a column of widgets (03 §8): a UIGrid of
 * one row (UI_HORIZONTAL) or one column (UI_VERTICAL) that is filled in
 * order.
 *
 *     UIBox *buttons = new UIBox(UI_HORIZONTAL);
 *     buttons->add(help);
 *     buttons->addStretch();          (pushes what follows to the end)
 *     buttons->add(ok);
 *     buttons->add(cancel);
 *
 * Gaps, stretching and alignment are the grid's: the look's spacing of
 * the box's kind between widgets, extra room to the widgets that are
 * expanding() along the box (or to those given a stretch), and across it
 * expanding widgets fill the box while the others keep their preferred
 * size (left in a column, centred in a row).
 *
 * Ownership: as UIGrid.
 */
#ifndef UI_WIDGETS_BOX_H
#define UI_WIDGETS_BOX_H

#include "ui/widgets/UIGrid.h"

class UIBox : public UIGrid {
public:
    explicit UIBox(UIOrientation o, UISpacing gap = UI_SPACING_RELATED);

    /* Appends `w` (owned); `stretch` is its share of the extra room along
     * the box (-1: automatic, see UIGrid), `align` its place across the
     * box. Returns `w`. */
    UIWidget *add(UIWidget *w, int stretch = -1, UIAlign align = UI_ALIGN_AUTO);
    /* An empty place that takes a share of the extra room. */
    void      addStretch(int stretch = 1);
    /* Widgets (not stretches) along the box all get the size of the
     * largest. */
    void      setUniform(bool uniform) { UIGrid::setUniform(_orientation, uniform); }
    UIOrientation orientation() const { return _orientation; }
    int       count() const { return _count; }

private:
    UIOrientation _orientation;
    int           _count;   /* places used, stretches included */
};

#endif /* UI_WIDGETS_BOX_H */
