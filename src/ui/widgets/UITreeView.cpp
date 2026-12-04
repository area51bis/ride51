#include "ui/widgets/UITreeView.h"

#include "ui/UILook.h"

/* Whether `node` is `ancestor` or lies below it. */
static bool within(const UITreeNode *node, const UITreeNode *ancestor)
{
    for (; node; node = node->parent()) {
        if (node == ancestor) {
            return true;
        }
    }
    return false;
}

UITreeView::UITreeView() : _root(new UITreeNode("")), _expandAllLevels(-1), _editNode(NULL),
      _editor(NULL)
{
    core_array_init(&_rows, sizeof(Row));
    _root->_view = this;
    _root->_expanded = true;
}

UITreeView::~UITreeView()
{
    _edit.cancel();
    _root->_view = NULL;   /* no updates while the nodes go */
    delete _root;
    core_array_fini(&_rows);
}

void UITreeView::clear()
{
    _root->clearChildren();
}

/* ---- Rows -------------------------------------------------------------- */

UITreeNode *UITreeView::nodeAt(int row) const
{
    return row >= 0 && row < rowCount() ? rowAt(row).node : NULL;
}

int UITreeView::rowOf(const UITreeNode *node) const
{
    int i;
    for (i = 0; i < rowCount(); i++) {
        if (rowAt(i).node == node) {
            return i;
        }
    }
    return -1;
}

void UITreeView::addRows(const UITreeNode *parent, int depth, uint32_t guides)
{
    int i, n = parent->childCount();
    for (i = 0; i < n; i++) {
        Row r;
        r.node = parent->child(i);
        r.depth = depth;
        r.guides = guides;
        r.last = i == n - 1;
        core_array_append(&_rows, &r);
        if (r.node->expanded()) {
            /* Below a node that is not the last, its parent's line goes on. */
            uint32_t bit = (!r.last && depth >= 1 && depth < 32) ? 1u << depth : 0;
            addRows(r.node, depth + 1, guides | bit);
        }
    }
}

void UITreeView::rebuild(UITreeNode *keep)
{
    cancelEdit();   /* its row may be gone or elsewhere */
    core_array_clear(&_rows);
    addRows(_root, 0, 0);
    while (keep && keep != _root && rowOf(keep) < 0) {
        keep = keep->parent();   /* hidden by a collapse: its visible ancestor */
    }
    rowsChanged(keep && keep != _root ? rowOf(keep) : -1);
}

/* The user opened or closed `node` (or its subtree, `all`): its rows changed. */
void UITreeView::expandByUser(UITreeNode *node, bool open, bool all)
{
    if (all) {
        node->expandAll(_expandAllLevels);
    } else {
        node->setExpanded(open);
    }
    notify(UI_NOTIFY_RESIZED);
}

void UITreeView::nodeRemoving(UITreeNode *node)
{
    UITreeNode *sel = selectedNode();
    if (sel && within(sel, node)) {
        setSelected(node->parent() == _root ? -1 : rowOf(node->parent()));
    }
}

void UITreeView::setSelectedNode(UITreeNode *node)
{
    UITreeNode *p;
    if (!node) {
        setSelected(-1);
        return;
    }
    for (p = node->parent(); p && p != _root; p = p->parent()) {
        p->setExpanded(true);
    }
    setSelected(rowOf(node));
}

void UITreeView::toggle(UITreeNode *node)
{
    expandByUser(node, !node->expanded(), false);
}

/* ---- Painting ---------------------------------------------------------- */

void UITreeView::paintRow(UIPaintContext &ctx, const UIRect &r, int row)
{
    UITreeRowView v;
    rowView(row, &v);
    ctx.look->paintTreeRow(ctx, r, v);
}

/* What the look draws of row `row`. */
void UITreeView::rowView(int row, UITreeRowView *out) const
{
    const Row &rw = rowAt(row);
    UITreeRowView &v = *out;
    v.text = rw.node->text().cStr();
    v.len = rw.node->text().length();
    v.icon = rw.node->icon();
    v.badge = rw.node->badge();
    v.badgeRole = rw.node->badgeRole();
    v.accentFrom = (size_t)CORE_MIN(rw.node->accentFrom(), (int)v.len);
    v.accent = rw.node->accentRole();
    v.depth = rw.depth;
    v.guides = rw.guides;
    v.last = rw.last;
    v.expandable = rw.node->expandable();
    v.expanded = rw.node->expanded();
    v.selected = row == selected();
    v.focused = hasFocus();
    v.enabled = effectivelyEnabled();
}

/* ---- Editing in place ---------------------------------------------------- */

bool UITreeView::editRow(int row, int from, const char *text, RowEditor *editor)
{
    const UILook *l = look();
    UIRect        rows = rowsRect();
    UITreeRowView v;
    if (!l || row < 0 || row >= rowCount()) {
        return false;
    }
    cancelEdit();
    setSelected(row);
    scroller().jumpTo(scroller().target());   /* the row where it is going: no glide under it */
    rowView(row, &v);
    int y = rows.y + row * l->lineHeight() - scroller().position();
    if (y < rows.y || y + l->lineHeight() > rows.bottom() ||
        !_edit.open(this, rows.x + l->treeTextX(v) + from * l->charWidth(), y, rows.right(),
                    text, this)) {
        return false;
    }
    _editNode = rowAt(row).node;
    _editor = editor;
    return true;
}

UITextInput *UITreeView::rowEditor() const
{
    return _edit.input();
}

void UITreeView::cancelEdit()
{
    _edit.cancel();
}

void UITreeView::inlineEdited(const char *text)
{
    if (_editor != NULL) {
        _editor->rowEdited(_editNode, text);
    }
}

bool UITreeView::onMouse(const UIMouseEvent &e)
{
    if (e.kind == UI_MOUSE_WHEEL || e.kind == UI_MOUSE_DOWN) {
        cancelEdit();   /* the row would move under it, or another is chosen */
    }
    return UIListControl::onMouse(e);
}

const UIString &UITreeView::rowText(int row) const
{
    return rowAt(row).node->text();
}

/* ---- Events ------------------------------------------------------------ */

bool UITreeView::activateRow(int row)
{
    UITreeNode *n = nodeAt(row);
    if (notify(UI_NOTIFY_ACTIVATED)) {
        return true;
    }
    if (n && n->expandable()) {
        toggle(n);
        return true;
    }
    return false;
}

/* A click on a node's expander expands or collapses it (its row: a double click, activation). */
bool UITreeView::pressRow(int row, int x, int clicks)
{
    const UILook *l = look();
    const Row &rw = rowAt(row);
    int ex = l ? l->treeExpanderX(rw.depth) : 0;
    CORE_UNUSED(clicks);
    if (l && rw.node->expandable() && x >= ex && x < ex + l->treeExpanderWidth()) {
        toggle(rw.node);
        return true;
    }
    return false;
}

bool UITreeView::onKey(const UIKeyEvent &e)
{
    UITreeNode *n = selectedNode();
    if (!n || (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT))) {
        return UIListControl::onKey(e);
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_RIGHT:
        if (n->expandable() && !n->expanded()) {
            expandByUser(n, true, false);
        } else if (n->expanded() && n->childCount() > 0) {
            choose(selected() + 1);
        }
        return true;
    case PLAT_SCANCODE_LEFT:
        if (n->expanded() && n->expandable()) {
            expandByUser(n, false, false);
        } else if (n->parent() != _root) {
            choose(rowOf(n->parent()));
        }
        return true;
    default:
        return UIListControl::onKey(e);
    }
}

bool UITreeView::onText(uint32_t codepoint, uint32_t modifiers)
{
    UITreeNode *n = selectedNode();
    if (n && !(modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT))) {
        switch (codepoint) {
        case '+':
            expandByUser(n, true, false);
            return true;
        case '-':
            expandByUser(n, false, false);
            return true;
        case '*':
            expandByUser(n, true, true);
            return true;
        default:
            break;
        }
    }
    return UIListControl::onText(codepoint, modifiers);
}
