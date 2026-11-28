/*
 * ui/widgets/UISections.h - Sections side by side under one header row
 * (IntelliJ's Debug tool window: Frames, Variables, Watches): each
 * section's title at its start on the row, no frame around each; a line
 * between two sections, which moves as a splitter's bar.
 *
 *   ─ Call Stack ──────┬─ Variables ─────────────┬─ Watches ──────
 *   ► twice  types.c:22│ n = {int} 3             │ counter * 2 = 14
 *
 * The sections are a UISplitter's panes (setLinedBars), shared in
 * proportion to the shares given; the header follows them as they move.
 *
 * Limits: at most UISectionHeaderView::MAX_SECTIONS sections, side by side
 * only.
 * Ownership: owns its splitter and, through it, the sections.
 * Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_SECTIONS_H
#define UI_WIDGETS_SECTIONS_H

#include "ui/UIStringList.h"
#include "ui/widgets/UISplitter.h"

class UISections : public UIWidget {
public:
    UISections();

    /* Appends a section (`content` owned) with its title and its share of the width (any
     * unit, in proportion to the others'); returns `content`. */
    UIWidget   *addSection(const char *title, UIWidget *content, int share);
    int         sectionCount() const { return _titles.count(); }
    UISplitter *splitter() const { return _splitter; }
    /* The header row, in the widget's coordinates. */
    UIRect      headerRect() const;

    virtual void   layout();
    virtual void   paint(UIPaintContext &ctx);
    /* A line moved: the header follows. */
    virtual bool   onNotify(const UINotification &n);
    virtual bool   expanding(UIOrientation o) const;
    virtual UISize preferredSize() const;

private:
    UISplitter  *_splitter;
    UIStringList _titles;
};

#endif /* UI_WIDGETS_SECTIONS_H */
