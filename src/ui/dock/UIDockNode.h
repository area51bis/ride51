/*
 * ui/dock/UIDockNode.h - A node of the docking tree (03 §6, D-032).
 *
 * The dock area (UIDockArea) arranges its panels in a tree of nodes:
 *   - UIDockSplit: children side by side or one above the other, with
 *     movable bars between them;
 *   - UIDockGroup: a tab group of panels, one shown at a time;
 *   - UIDockCenter: the document area (the desktop of the application's
 *     windows), always present exactly once.
 * Nodes are widgets, so the tree is also the widget tree that is painted
 * and receives input; the dock area creates and destroys them.
 *
 * Thread-safety: UI thread only.
 */
#ifndef UI_DOCK_DOCK_NODE_H
#define UI_DOCK_DOCK_NODE_H

#include "ui/UILook.h"

class UIDockSplit;

/* A side of a node, where something docks. UI_DOCK_CENTER is only a drop
 * place: in the middle of a group (a new tab) or of the document area. */
enum UIDockSide {
    UI_DOCK_LEFT,
    UI_DOCK_RIGHT,
    UI_DOCK_TOP,
    UI_DOCK_BOTTOM,
    UI_DOCK_CENTER
};

enum UIDockNodeKind {
    UI_DOCK_SPLIT,
    UI_DOCK_GROUP,
    UI_DOCK_DOCUMENTS
};

/* UI_HORIZONTAL for the left and right sides, UI_VERTICAL for the others. */
UIOrientation uiDockSideOrientation(UIDockSide side);
/* Whether the side comes first along its orientation (left, top). */
bool          uiDockSideFirst(UIDockSide side);

class UIDockNode : public UIWidget {
public:
    UIDockNodeKind kind() const { return _kind; }
    /* The split that holds this node, or NULL (the root, a floating group). */
    UIDockSplit *parentSplit() const { return _split; }
    /* Whether anything of the node shows: the document area always, a group
     * with a panel that is not hidden, a split with such a child. */
    virtual bool hasVisibleContent() const = 0;

protected:
    explicit UIDockNode(UIDockNodeKind kind) : _kind(kind), _split(NULL) {}

private:
    friend class UIDockSplit;

    UIDockNodeKind _kind;
    UIDockSplit   *_split;
};

#endif /* UI_DOCK_DOCK_NODE_H */
