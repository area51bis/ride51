/*
 * ui/widgets/UITreeNode.h - A node of a UITreeView: a text, children and
 * an expanded state.
 *
 * Lazy nodes: a node marked with setLazy(true) shows an expander before it
 * has children; the first time it is expanded it calls populate(), which a
 * subclass overrides to add the children then (a directory read when it is
 * opened, the members of a structure in a debugger).
 *
 * Ownership: a node owns its children; deleting a node deletes its subtree
 * and detaches it from its parent. The tree view owns its root.
 * Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_TREE_NODE_H
#define UI_WIDGETS_TREE_NODE_H

#include "core/array.h"
#include "ui/UIIcon.h"
#include "ui/UIString.h"
#include "ui/UITheme.h"

class UITreeView;

class UITreeNode {
public:
    explicit UITreeNode(const char *text);
    virtual ~UITreeNode();

    const UIString &text() const { return _text; }
    void            setText(const char *utf8);
    /* Shown before the text by looks that draw icons. Default: none. */
    UIIcon          icon() const { return _icon; }
    void            setIcon(UIIcon icon);
    /* The text from byte `from` on in `role`'s color (a value that changed); NO_ACCENT:
     * all of it in the row's. */
    enum { NO_ACCENT = 0x7FFFFFFF };
    void            setAccent(int from, UIRole role);
    int             accentFrom() const { return _accentFrom; }
    UIRole          accentRole() const { return _accentRole; }
    /* A letter before the text in `role`'s color (a kind of name, as completion's badges:
     * UITokenStyle); 0: none (the default). */
    void            setBadge(uint32_t badge, UIRole role);
    uint32_t        badge() const { return _badge; }
    UIRole          badgeRole() const { return _badgeRole; }

    UITreeNode *parent() const { return _parent; }
    int         childCount() const { return (int)_children.count; }
    UITreeNode *child(int index) const;
    /* Index among its parent's children, -1 for a node without parent. */
    int         index() const;
    /* Nodes between this one and the tree's root (0 for top-level nodes). */
    int         depth() const;

    /* Appends `node` (taking ownership) and returns it. */
    UITreeNode *addChild(UITreeNode *node);
    UITreeNode *addChild(const char *text) { return addChild(new UITreeNode(text)); }
    /* Appends every child of `from` (a node of no tree view), in their order, as one change
     * of the view's rows (a tree made apart, then shown at once). */
    void        takeChildren(UITreeNode *from);
    /* Detaches `node` and gives its ownership back to the caller. */
    void        removeChild(UITreeNode *node);
    /* Deletes every child. A lazy node also collapses, and populates again
     * when next expanded (a refresh). */
    void        clearChildren();

    bool expanded() const { return _expanded; }
    /* Expanding a lazy node populates it first. Not notified. */
    void setExpanded(bool expanded);
    /* Expands this node and every node below it (populating lazy ones), `levels` below it at
     * most (-1: all; a lazy tree may never end: a list that points back at itself); collapses
     * this node and every node below it. */
    void expandAll(int levels = -1);
    void collapseAll();

    bool lazy() const { return _lazy; }
    void setLazy(bool lazy);
    /* Whether the node shows an expander. */
    bool expandable() const { return childCount() > 0 || (_lazy && !_populated); }

    /* Data of the application, not used by the tree. */
    void *data() const { return _data; }
    void  setData(void *data) { _data = data; }

protected:
    /* Adds the children of a lazy node; called once, before its first
     * expansion (and again after clearChildren). Default: nothing. */
    virtual void populate();

private:
    friend class UITreeView;

    UIString    _text;
    UIIcon      _icon;
    int         _accentFrom;
    UIRole      _accentRole;
    uint32_t    _badge;
    UIRole      _badgeRole;
    UITreeNode *_parent;
    CoreArray   _children;   /* UITreeNode* */
    UITreeView *_view;       /* set on the root of a tree view only */
    void       *_data;
    bool        _expanded;
    bool        _lazy;
    bool        _populated;

    UITreeView *view() const;
    /* Visible in the view: every ancestor expanded. */
    bool        shown() const;
    /* Something about this node changed; with `rowsChanged`, the rows of
     * the view below it (when they are shown). */
    void        changed(bool rowsChanged);
    /* expandAll and collapseAll without updating the view. */
    void        expandSubtree(int levels);
    void        collapseSubtree();

    UITreeNode(const UITreeNode &);
    UITreeNode &operator=(const UITreeNode &);
};

#endif /* UI_WIDGETS_TREE_NODE_H */
