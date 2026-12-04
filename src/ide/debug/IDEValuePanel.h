/*
 * ide/debug/IDEValuePanel.h - What the Variables and Watches sections of
 * the Debug panel (IDEDebugPanel) share
 * (08 §1, IntelliJ's): a tree of values in the frame chosen of the call
 * stack (IDEFrames), each row "name = {type} value" as the language
 * writes it (IDEVariables::format).
 *
 * The rows are a UITreeView's, so they open and close as every tree's do
 * (a click on the row or its expander, Right and Left, '+' and '-',
 * Enter). A subclass gives the roots (addRoots): variables (addVariable),
 * groups (addGroup: Globals, whose parts addGroupParts gives when it is
 * open), or the values of expressions (addValue: an object of the
 * program's types is shown as a variable is; a number, a pointer an
 * expression made, or why it has no value, as text). A struct, an array,
 * a pointer that is not null and a group open: a struct's fields, an
 * array's elements, what a pointer points at ("*p"); their parts are read
 * when they are opened. What is open stays so across stops (by the path
 * of names that leads to it). A value that changed since the stop before
 * is in the changed color (DEBUG_CHANGED).
 * A local in the frame is read there (once the frame is set up: "not set
 * up yet" in a prologue); one the compiler keeps in a register is read
 * from that register (or its part: IXH) where it holds it; elsewhere it
 * shows "not in a register here"; one the compiler took out, "optimized
 * out". A pointer to characters shows the string it points at too (its
 * first STRING_CHARS); near pointers point into the segment of their
 * register (DS), far ones are segment:offset.
 *
 * Each row knows C's expression for what it shows (expressionAt: "p",
 * "p.name[2]", "*p"), by which the debugger sets its value, and what the
 * debugger's value commands need of it (valueAt: where it is, what it
 * points at). Its numbers show as the formats say (IDEValueFormats: View
 * as, by its expression or its parent's; the panel's own), a pointer
 * given View as Array opens to that many elements ("p[0]", "p[1]"). A
 * value is "changed" by its default text, whatever its format. Rows are
 * counted as the tree shows them (UIListControl::selected).
 *
 * Memory is read in one request per level of what is shown, and one for
 * the strings (08 §3).
 * Limits: an array shows its first MAX_ELEMENTS elements; a global in a
 * 128K bank is read where the CPU sees it.
 * Ownership: owns its tree. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_VALUE_PANEL_H
#define IDE_DEBUG_VALUE_PANEL_H

#include "ide/debug/IDEDebugPanels.h"
#include "ide/debug/IDEExpression.h"
#include "ide/debug/IDEFrames.h"
#include "ide/debug/IDEValueFormats.h"
#include "ui/widgets/UITreeView.h"

class IDEValuePanel : public UIWidget {
public:
    enum { MAX_ELEMENTS = 100, MAX_LEVELS = 8, VALUE_CHARS = 120, STRING_CHARS = 64,
           MAX_STRINGS = 32, MAX_SHOWN_CHARS = 90, MAX_SHOWN_ROWS = 16 };

    IDEValuePanel();
    virtual ~IDEValuePanel();
    UITreeView *tree() const { return _tree; }
    /* Shows the values of frame `frame` of where the session stopped. */
    void update(IDEDebugSession &session, const IDEFrames &frames, int frame);
    /* Again, as the program is now (a value was set). */
    void refresh();
    /* The row chosen (the tree's selection), or -1. */
    int  currentRow() const { return _tree->selected(); }
    /* Opens (true) or closes row `row`; false if it has nothing to show or already is. */
    bool expand(int row, bool open);
    /* C's expression for the row's value ("" when it has none: a group, a message). */
    const char *expressionAt(int row) const;
    /* What the value commands act on of row `row`; false for a group or a message. */
    bool valueAt(int row, IDEValueRef *out) const;
    /* Opens row `row` with all its parts (MAX_LEVELS below it); closes every row. */
    void expandAll(int row);
    void collapseAll();
    /* How the values show (not owned; NULL: as their types say). */
    void setFormats(IDEValueFormats *formats) { _formats = formats; }
    /* Who opens a value's context menu, and what this panel is to it (not owned; NULL: the
     * panel's commands only, setCommands). */
    void setMenus(IDEValueMenus *menus, IDEValueMenuPlace place) { _menus = menus, _place = place; }
    /* Whether row `row` is a root's, and which root it is under (from 0), or -1. */
    bool isRootLine(int row) const;
    int  rootIndexAt(int row) const;
    /* The panel's commands (IDEPanelCommands). */
    void setCommands(UICommandTable *table, const IDEPanelKey *keys, int count)
    {
        _commands.set(table, keys, count);
    }
    /* What Enter or a double click on a value without parts runs: the first of `commands`
     * enabled (Edit watch, Set value). */
    void setActivate(const char *const *commands, int count)
    {
        _commands.setActivate(commands, count);
    }
    /* Edits row `row`'s value in place (IntelliJ's Set Value), the input holding `text`; Enter
     * gives it to `editor`. False for a row without a value. */
    bool editValue(int row, const char *text, UITreeView::RowEditor *editor);

    virtual void layout();
    /* Its rows as they are shown, up to MAX_SHOWN_CHARS by MAX_SHOWN_ROWS (an inspector of
     * one value: Evaluate's, the editor's tooltip's). */
    virtual UISize preferredSize() const;
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onNotify(const UINotification &n);
    virtual bool onContextMenu(int x, int y, bool keyboard);

protected:
    struct Node;
    class Row;

    /* The roots of this stop, with the add functions. */
    virtual void        addRoots() = 0;
    /* The parts of the group `group` (addGroup's), now open. Default: none. */
    virtual void        addGroupParts(int group);
    /* What it shows without any. */
    virtual const char *emptyText() const = 0;

    int  addVariable(int parent, const char *prefix, const IDEVariable &v);
    int  addGroup(const char *name, const char *path);
    /* An expression's value (or why it has none: `error`). */
    int  addValue(const char *name, const char *path, const char *expression,
                  const IDEExprValue &value, const char *error);
    void expandAtFirst(const char *path);
    IDEDebugSession *session() const { return _session; }
    const IDEFrames *frames() const { return _frames; }
    int              frame() const { return _frame; }

private:
    UITreeView      *_tree;
    IDEDebugSession *_session;     /* the last updated */
    const IDEFrames *_frames;
    int              _frame;
    CoreArray        _nodes;       /* Node *: what update() made */
    UIStringList     _expanded;    /* paths */
    UIStringList     _nowPaths, _nowValues;         /* this stop's values */
    UIStringList     _beforePaths, _beforeValues;   /* the stop before */
    unsigned         _stopSeen;
    int              _frameSeen;
    IDEPanelCommands _commands;
    IDEValueFormats       *_formats;
    IDEValueMenus         *_menus;
    IDEValueMenuPlace      _place;

    Node *node(int i) const { return *CORE_ARRAY_AT(&_nodes, Node *, (size_t)i); }
    /* The model's node of row `row`, or -1 (a message). */
    int   nodeOfRow(int row) const;
    void  clearNodes();
    int   addNode(int parent, const char *name, const char *path, int type,
                  const char *expression);
    /* Whether node `i` has parts to show (it may open). */
    bool  opens(const IDEVariables &vars, int i) const;
    /* Adds the parts of node `i`: fields and elements from its bytes, what a pointer points
     * at to be read, a group's. */
    void  addParts(const IDEVariables &vars, int i);
    /* The parts of the open nodes of [from, end), level by level, read. */
    void  readFrom(const IDEVariables &vars, int from);
    void  readNodes(int from);
    void  readStrings(const IDEVariables &vars, int from);
    /* Row of node `i` under `parent` (the tree's root for a root), with its parts'. */
    void  render(const IDEVariables &vars, int i, UITreeNode *parent);
    void  rowText(const IDEVariables &vars, int i, IDEValueFormat as, UIString *text,
                  int *valueAt, UIString *value) const;
    /* Node `i`'s parts the elements of the array its pointer is shown as (View as Array):
     * `count` of type `type` from `to`. */
    void  addElements(int i, int type, const RdpAddress &to, unsigned count);
    /* What node `i` points at (a pointer of the program's, a pointer an expression made);
     * false when it is no pointer or null. */
    bool  pointeeOf(const IDEVariables &vars, int i, RdpAddress *to, int *type) const;
    bool  changed(const char *path, const char *value) const;
    void  pointsAt(const IDEVariables &vars, const Node &n, UIString *value) const;
    /* What the tree has open now, into _expanded. */
    void  keepExpanded(const UITreeNode *from);
    /* A row opened for the first time: its parts read and shown (Row::populate). */
    void  populate(Row *row);
    void  showMessage(const char *text);
};

#endif /* IDE_DEBUG_VALUE_PANEL_H */
