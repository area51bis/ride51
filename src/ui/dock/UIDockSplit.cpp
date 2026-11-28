#include "ui/dock/UIDockSplit.h"

UIDockSplit::UIDockSplit(UIOrientation orientation)
    : UIDockNode(UI_DOCK_SPLIT), _splitter(new UISplitter(orientation))
{
    /* The panels are focus scopes: Tab stays inside them, and the bars are
     * moved with the mouse or the dock commands (ui.dock.stretch*). */
    _splitter->setBarFocusable(false);
    _splitter->setQuietBars(true);   /* no lines between panels */
    /* Shared in proportion until the dock area says which child holds the
     * documents (UIDockArea::refresh). */
    _splitter->setStretchPane(-1);
    addChild(_splitter);
}

UIDockNode *UIDockSplit::child(int index) const
{
    return static_cast<UIDockNode *>(_splitter->pane(index));   /* panes are nodes */
}

void UIDockSplit::insert(int index, UIDockNode *node, int size)
{
    CORE_ASSERT(node->_split == NULL);
    node->_split = this;
    _splitter->insertPane(index, node, size);
}

UIDockNode *UIDockSplit::take(int index)
{
    UIDockNode *node = static_cast<UIDockNode *>(_splitter->takePane(index));
    node->_split = NULL;
    return node;
}

UIDockNode *UIDockSplit::replace(int index, UIDockNode *node)
{
    UIDockNode *old;
    CORE_ASSERT(node->_split == NULL);
    node->_split = this;
    old = static_cast<UIDockNode *>(_splitter->replacePane(index, node));
    old->_split = NULL;
    return old;
}

bool UIDockSplit::hasVisibleContent() const
{
    int i;
    for (i = 0; i < count(); i++) {
        if (child(i)->hasVisibleContent()) {
            return true;
        }
    }
    return false;
}

void UIDockSplit::layout()
{
    _splitter->setRect(localRect());
}
