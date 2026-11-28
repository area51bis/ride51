/*
 * ui/dock/UIDockSplit.h - A split of the docking tree: child nodes side by
 * side (UI_HORIZONTAL) or one above the other (UI_VERTICAL), with movable
 * bars between them (03 §6).
 *
 * The children lie in a UISplitter that fills the node, so sizes, minimum
 * sizes, hidden children (nothing of them shows) and the maximized child
 * (solo) behave as in any splitter. Sizes are in units of the style.
 *
 * Ownership: the split owns its child nodes.
 */
#ifndef UI_DOCK_DOCK_SPLIT_H
#define UI_DOCK_DOCK_SPLIT_H

#include "ui/dock/UIDockNode.h"
#include "ui/widgets/UISplitter.h"

class UIDockSplit : public UIDockNode {
public:
    explicit UIDockSplit(UIOrientation orientation);

    UIOrientation orientation() const { return _splitter->orientation(); }
    UISplitter   *splitter() const { return _splitter; }

    int         count() const { return _splitter->paneCount(); }
    UIDockNode *child(int index) const;
    int         indexOf(const UIDockNode *node) const { return _splitter->indexOf(node); }
    int         size(int index) const { return _splitter->paneSize(index); }
    void        setSize(int index, int size) { _splitter->setPaneSize(index, size); }

    /* Inserts `node` (owned) at `index` with a size in units. */
    void        insert(int index, UIDockNode *node, int size);
    /* Detaches child `index` and gives it back to the caller. */
    UIDockNode *take(int index);
    /* Puts `node` in the place (and size) of child `index`; returns the old
     * child to the caller. */
    UIDockNode *replace(int index, UIDockNode *node);

    virtual bool hasVisibleContent() const;
    virtual void layout();

private:
    UISplitter *_splitter;
};

#endif /* UI_DOCK_DOCK_SPLIT_H */
