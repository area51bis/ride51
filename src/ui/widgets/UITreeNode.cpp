#include "ui/widgets/UITreeNode.h"

#include "ui/widgets/UITreeView.h"

UITreeNode::UITreeNode(const char *text)
    : _text(text), _icon(UI_ICON_NONE), _accentFrom(NO_ACCENT), _accentRole(UI_ROLE_LIST_FG),
      _badge(0), _badgeRole(UI_ROLE_LIST_FG),
      _parent(NULL), _view(NULL), _data(NULL),
      _expanded(false), _lazy(false), _populated(false)
{
    core_array_init(&_children, sizeof(UITreeNode *));
}

UITreeNode::~UITreeNode()
{
    int i;
    if (_parent) {
        _parent->removeChild(this);
    }
    for (i = 0; i < childCount(); i++) {
        UITreeNode *c = child(i);
        c->_parent = NULL;   /* nothing to detach from: the whole array goes */
        delete c;
    }
    core_array_fini(&_children);
}

UITreeNode *UITreeNode::child(int index) const
{
    return *CORE_ARRAY_AT(&_children, UITreeNode *, (size_t)index);
}

int UITreeNode::index() const
{
    int i;
    for (i = 0; _parent && i < _parent->childCount(); i++) {
        if (_parent->child(i) == this) {
            return i;
        }
    }
    return -1;
}

int UITreeNode::depth() const
{
    int d = 0;
    const UITreeNode *n;
    for (n = _parent; n && n->_parent; n = n->_parent) {
        d++;
    }
    return d;
}

UITreeView *UITreeNode::view() const
{
    const UITreeNode *n = this;
    while (n->_parent) {
        n = n->_parent;
    }
    return n->_view;
}

bool UITreeNode::shown() const
{
    const UITreeNode *n;
    if (!_parent) {
        return false;   /* the root itself has no row */
    }
    for (n = _parent; n->_parent; n = n->_parent) {
        if (!n->_expanded) {
            return false;
        }
    }
    return true;   /* the root's children are always shown */
}

void UITreeNode::changed(bool rowsChanged)
{
    UITreeView *v = view();
    if (!v) {
        return;
    }
    if (rowsChanged && (!_parent || shown())) {
        v->rebuild(v->selectedNode());
    } else {
        v->invalidate();   /* an expander or a text may have changed */
    }
}

void UITreeNode::setText(const char *utf8)
{
    _text.set(utf8);
    changed(false);
}

void UITreeNode::setIcon(UIIcon icon)
{
    _icon = icon;
    changed(false);
}

void UITreeNode::setAccent(int from, UIRole role)
{
    _accentFrom = from;
    _accentRole = role;
    changed(false);
}

void UITreeNode::setBadge(uint32_t badge, UIRole role)
{
    _badge = badge;
    _badgeRole = role;
    changed(false);
}

UITreeNode *UITreeNode::addChild(UITreeNode *node)
{
    CORE_ASSERT(node && !node->_parent && !node->_view);
    node->_parent = this;
    core_array_append(&_children, &node);
    changed(true);
    return node;
}

void UITreeNode::takeChildren(UITreeNode *from)
{
    CORE_ASSERT(from->view() == NULL);
    for (int i = 0; i < from->childCount(); i++) {
        UITreeNode *c = from->child(i);
        c->_parent = this;
        core_array_append(&_children, &c);
    }
    core_array_clear(&from->_children);
    changed(true);
}

void UITreeNode::removeChild(UITreeNode *node)
{
    UITreeView *v = view();
    int i = node->index();
    CORE_ASSERT(node->_parent == this && i >= 0);
    if (v) {
        v->nodeRemoving(node);
    }
    core_array_remove(&_children, (size_t)i);
    node->_parent = NULL;
    changed(true);
}

void UITreeNode::clearChildren()
{
    UITreeView *v = view();
    int i;
    for (i = 0; i < childCount(); i++) {
        UITreeNode *c = child(i);
        if (v) {
            v->nodeRemoving(c);
        }
        c->_parent = NULL;
        delete c;
    }
    core_array_clear(&_children);
    _populated = false;
    if (_lazy) {
        _expanded = false;
    }
    changed(true);
}

void UITreeNode::setLazy(bool lazy)
{
    _lazy = lazy;
    changed(false);
}

void UITreeNode::populate()
{
}

void UITreeNode::setExpanded(bool expanded)
{
    if (expanded == _expanded) {
        return;
    }
    if (expanded && _lazy && !_populated) {
        _populated = true;   /* first: populate() may add children */
        populate();
    }
    _expanded = expanded;
    changed(true);
}

void UITreeNode::expandSubtree(int levels)
{
    int i;
    if (_lazy && !_populated) {
        _populated = true;
        populate();
    }
    _expanded = true;
    for (i = 0; levels != 0 && i < childCount(); i++) {
        child(i)->expandSubtree(levels < 0 ? levels : levels - 1);
    }
}

void UITreeNode::expandAll(int levels)
{
    expandSubtree(levels);
    changed(true);   /* once, not per node */
}

void UITreeNode::collapseSubtree()
{
    _expanded = false;
    for (int i = 0; i < childCount(); i++) {
        child(i)->collapseSubtree();
    }
}

void UITreeNode::collapseAll()
{
    collapseSubtree();
    changed(true);
}
