/*
 * ui/dock/UIDockDrag.h - Dragging a panel in a dock area: where it would
 * go, the mark that shows it, and the move when it is dropped (03 §6).
 *
 * The panel dragged is a tab (or the row of tabs) of a docked group, or a
 * floating panel by its tab (it moves with the pointer; by the row of tabs
 * away from them a floating group only moves, as a window by its title,
 * never docked: UIDockGroup). Places,
 * from a point:
 *   - a group's row of tabs, first (also where it lies along an edge of
 *     the tree): a tab, before the tab under the pointer (in its own group,
 *     this reorders the tabs);
 *   - the band along an edge of the docked tree: docked along that edge;
 *   - a group's body: its outer quarters split it, its middle adds a tab;
 *   - the documents: their outer quarters dock beside them, their middle
 *     floats the panel there (a floating panel just moves);
 *   - with Ctrl held, a floating panel only moves.
 * Floating panels are not places.
 *
 * Owned by the dock area, a friend of it.
 */
#ifndef UI_DOCK_DOCK_DRAG_H
#define UI_DOCK_DOCK_DRAG_H

#include "ui/dock/UIDockArea.h"

class UIDockDrag {
public:
    explicit UIDockDrag(UIDockArea *area);

    bool begin(UIDockPanel *panel);
    bool active() const { return _panel != NULL; }
    UIDockPanel *panel() const { return _panel; }
    /* A floating panel: its group moves with the pointer. */
    bool floating() const { return _floating; }
    /* `local` is in the area's units. */
    void moveTo(UIPoint local, uint32_t modifiers);
    void finish(UIPoint local, uint32_t modifiers, bool drop);
    UIDockDrop dropAt(UIPoint local, uint32_t modifiers) const;

private:
    UIDockArea  *_area;
    UIDockPanel *_panel;
    bool         _floating;   /* a floating panel, moving with the pointer */

    UIDockDrop  treeDrop(UIPoint p, uint32_t modifiers) const;
    UIDockDrop  groupDrop(UIDockGroup *g, UIPoint p) const;
    UIDockNode *nodeAt(UIPoint p) const;
    bool        overFloat(UIPoint p) const;
    void        perform(const UIDockDrop &d);
};

#endif /* UI_DOCK_DOCK_DRAG_H */
