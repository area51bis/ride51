/*
 * ui/widgets/UITreeView.h - Tree of text nodes with one selection and a
 * vertical scroll bar (spec §4.3).
 *
 * The visible nodes form the rows of a UIListControl, so the list keys and
 * mouse work as in a list box: Up/Down, PageUp/PageDown, Home/End,
 * type-ahead by first letter, the wheel. Besides:
 *   Right expands the node, or goes to its first child if expanded;
 *   Left collapses it, or goes to its parent;
 *   '+' expands, '-' collapses, '*' expands the whole subtree;
 *   Enter and double-click send UI_NOTIFY_ACTIVATED; when nobody handles
 *   it, they expand or collapse a node with children (and Enter on a leaf
 *   goes on to the window's default button);
 *   a click on the expander expands or collapses.
 * A row's text can be edited in place (editRow, UIInlineEdit: IntelliJ's
 * Set Value in its debugger's tree) from a character of its text; a press,
 * the wheel or the rows changing leave the row as it was.
 * Every selection change made by the user sends UI_NOTIFY_CHANGED; every
 * node the user opens or closes, UI_NOTIFY_RESIZED (its rows changed).
 * Expanding and collapsing are not notified. Collapsing a node that holds
 * the selection moves it to that node; removing the selected node moves it
 * to its parent.
 *
 * Limits: single selection; no horizontal scrolling (rows wider than the
 * view are cut); indentation guides are drawn for the first 31 levels.
 * Ownership: the view owns its nodes (through its invisible root) and its
 * scroll bar.
 */
#ifndef UI_WIDGETS_TREE_VIEW_H
#define UI_WIDGETS_TREE_VIEW_H

#include "ui/widgets/UIListControl.h"
#include "ui/widgets/UIInlineEdit.h"
#include "ui/widgets/UITreeNode.h"

class UITreeView : public UIListControl, private UIInlineEdit::Listener {
public:
    /* Who takes the text of a row edited in place. */
    class RowEditor {
    public:
        virtual ~RowEditor() {}
        /* `node`'s row was edited to `text` (Enter). The editor is gone already. */
        virtual void rowEdited(UITreeNode *node, const char *text) = 0;
    };

    UITreeView();
    virtual ~UITreeView();

    /* The invisible root: its children are the top-level nodes. */
    UITreeNode *root() const { return _root; }
    /* How many levels below a node '*' expands (-1: all, the default; a lazy tree that may
     * never end sets a limit). */
    void        setExpandAllLevels(int levels) { _expandAllLevels = levels; }
    /* Deletes every node. */
    void        clear();

    /* Node of a visible row, or NULL. */
    UITreeNode *nodeAt(int row) const;
    /* Row of a node, -1 when it is not visible (an ancestor is collapsed). */
    int         rowOf(const UITreeNode *node) const;

    UITreeNode *selectedNode() const { return nodeAt(selected()); }
    /* Expands its ancestors and selects it (NULL: nothing). Not notified. */
    void        setSelectedNode(UITreeNode *node);

    /* Edits row `row` in place from character `from` of its text: an input over the rest of
     * the row holding `text`, all of it selected, with the focus; false when the row is not
     * shown. */
    bool         editRow(int row, int from, const char *text, RowEditor *editor);
    /* The input of a row being edited; NULL: none. */
    UITextInput *rowEditor() const;
    /* Leaves the edit as the row was. */
    void         cancelEdit();

    virtual int  rowCount() const { return (int)_rows.count; }
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);

protected:
    virtual void paintRow(UIPaintContext &ctx, const UIRect &r, int row);
    virtual const UIString &rowText(int row) const;
    virtual bool activateRow(int row);
    virtual bool pressRow(int row, int x, int clicks);

private:
    friend class UITreeNode;

    struct Row {
        UITreeNode *node;
        int         depth;
        uint32_t    guides;   /* UITreeRowView::guides */
        bool        last;
    };

    UITreeNode *_root;
    int         _expandAllLevels;
    CoreArray   _rows;   /* Row: the visible nodes, top to bottom */
    UIInlineEdit _edit;       /* a row edited in place */
    UITreeNode  *_editNode;   /* its node */
    RowEditor   *_editor;     /* who takes its text */

    const Row &rowAt(int row) const { return *CORE_ARRAY_AT(&_rows, Row, (size_t)row); }
    void addRows(const UITreeNode *parent, int depth, uint32_t guides);
    /* Rebuilds the rows; `keep` stays selected (or its closest visible
     * ancestor). */
    void rebuild(UITreeNode *keep);
    /* `node` is about to leave the tree: the selection must not stay in it. */
    void nodeRemoving(UITreeNode *node);
    void toggle(UITreeNode *node);
    void expandByUser(UITreeNode *node, bool open, bool all);
    void rowView(int row, struct UITreeRowView *out) const;
    virtual void inlineEdited(const char *text);
};

#endif /* UI_WIDGETS_TREE_VIEW_H */
