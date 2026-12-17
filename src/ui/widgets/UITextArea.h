/*
 * ui/widgets/UITextArea.h - Multi-line plain text field (spec §4.3) with
 * vertical and horizontal scroll bars. Lines are not wrapped.
 *
 * Keys: those of every UITextEdit, plus Up/Down, PageUp/PageDown (the
 * cursor keeps its column across shorter lines) and Ctrl+Home/End, with
 * Shift to select; Enter breaks the line. Tab is left to the dialog (it
 * moves the focus), and Enter never reaches the default button.
 * Mouse: as every UITextEdit (triple-click selects a line); dragging past
 * an edge scrolls; the wheel scrolls three lines (Shift or a sideways
 * wheel: columns).
 * Every change made by the user sends UI_NOTIFY_CHANGED; setText does not.
 *
 * Scrolling (UIScroller, D-039): in units on both axes, so in the modern
 * look the text slides (wheel, pages, the cursor brought into view) and
 * lines and characters may show in part at the edges; in the retro look
 * it moves by whole lines and columns.
 *
 * Subclasses (the code editor) add a gutter, their own roles and keys
 * through the protected hooks; tabs show to the next stop of the editor's
 * tab width (a plain area turns them into spaces as they come in). They
 * may hide lines (folded code: setRows): the area shows, scrolls and
 * moves by rows, and a line whose next lines are hidden ends in a "...".
 *
 * Limits: those of UITextEdit. One font, no wrapping; the selection shows
 * only while the area has the focus.
 * Ownership: the area owns its scroll bars.
 */
#ifndef UI_WIDGETS_TEXT_AREA_H
#define UI_WIDGETS_TEXT_AREA_H

#include "ui/UIScroller.h"
#include "ui/text/UILineWidths.h"
#include "ui/widgets/UIScrollBar.h"
#include "ui/widgets/UITextEdit.h"

class UITextArea : public UITextEdit, private UIScrollerClient {
public:
    explicit UITextArea(int maxChars = 0);
    virtual ~UITextArea();

    /* The first line and column shown (maybe in part); the line of the first row. */
    int  firstLine() const;
    int  firstColumn() const;
    /* Scrolls the view there at once (clamped); the cursor does not move. */
    void scrollTo(int line, int column);
    /* A jump's view (IntelliJ's): the cursor's line in the middle of the view, unless it is
     * shown already (not on the first or last line shown); at once, or once laid out. */
    /* The cursor's line in the middle of the view, or (`below`) the row so many below its. */
    void centerCursor(int below = 0);
    /* Lines and columns shown whole. */
    int  visibleLines() const;
    int  visibleColumns() const;
    /* The rows the lines show in (setRows), the row of a line and the line of a row. */
    int  rowCount() const { return _rows ? _rows->rowCount() : lineCount(); }
    int  rowOf(int line) const { return _rows ? _rows->rowOfLine(line) : line; }
    int  lineOf(int row) const { return _rows ? _rows->lineOfRow(row) : row; }
    /* The scroll positions, in units. */
    UIScroller &verticalScroller() { return _down; }
    UIScroller &horizontalScroller() { return _across; }

    UIScrollBar *verticalBar() const { return _vbar; }
    UIScrollBar *horizontalBar() const { return _hbar; }

    virtual void paint(UIPaintContext &ctx);
    virtual void layout();
    /* Room for its text size (default 40 x 8) and the scroll bars. */
    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const;
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual bool onNotify(const UINotification &n);
    /* The line and caret commands (UI_COMMAND_DUPLICATE...): the edits while it can be
     * edited, the carets always. */
    virtual bool focusCommandState(UICommandId id, bool *enabled) const;
    virtual void runFocusCommand(UICommandId id);
    virtual void convertUnits(const UIStyleChange &change);
    virtual void setScrollBarsWhenNeeded(bool whenNeeded);
    /* A keyboard context menu opens under the cursor. */
    virtual UIPoint contextMenuPoint() const;
    /* Where the character at `pos` shows (local; maybe outside the view). */
    UIRect  cellRect(UITextPos pos) const;
    /* Spaces shown as '·' and tabs as '→' (then blanks to their stop), in
     * EDITOR_WHITESPACE (the code editor's Show whitespaces). */
    void    setShowWhitespaces(bool show);
    bool    showWhitespaces() const { return _whitespaces; }

protected:
    /* The rectangle the text shows in: right of the gutter, above and left
     * of the bars. */
    UIRect textRect() const;
    int    lineHeight() const;
    int    charWidth() const;
    /* Moves every cursor `lines` up (< 0) or down, keeping its column. */
    void   moveLines(int lines, bool extend);
    /* Measures every line again (the tab width changed). */
    void   remeasure();
    /* The rows it shows (not owned; NULL: a line a row), also those its editor moves by.
     * Call rowsChanged() when they change. */
    void   setRows(const UITextRows *rows);
    void   rowsChanged();
    /* Whether `line`'s next lines are hidden (shown by a "..." after its text); not by
     * default. */
    virtual bool foldedAfter(int line) const;
    /* Before the cursor is brought into view: a subclass shows lines it hid there. */
    virtual void showCursors();
    /* The widest of the rows inserted (UITextRows::insertedText) in columns; none by default. */
    virtual int  insertedColumns() const;
    /* The text role of each display column of inserted row `row` (its text `text`), as
     * lineColors; none by default. */
    virtual void insertedColors(int row, CoreStr text, int columns, CoreArray *out);
    /* The problems to mark in inserted row `row` (its text `text`), as lineProblems; none by
     * default. */
    virtual void insertedProblems(int row, CoreStr text, CoreArray *out);
    /* The row and display column at `y`, `x` (in the widget), as positionAt reads them,
     * unclamped. */
    int          rowAt(int y) const;
    int          columnAt(int x) const;
    /* The first line shown and how far past its row's top the view is (keepView). */
    struct ViewTop {
        int line, offset;
    };
    ViewTop viewTop() const;
    /* After rows changed (folded, opened): `top` shown first again, as far into its row (at
     * its row's top when it is hidden now), the view not moved otherwise. */
    void    keepView(const ViewTop &top);
    /* An inserted row's roles (insertedText's): the input's on EDITOR_INSERTED by default. */
    virtual void insertedStyle(int row, UITextLineView &v) const;
    /* The scroll bars in step with the text's rows and the view's size. */
    void   syncBars();


    /* A subclass with a gutter (line numbers) gives its width in units
     * and paints a line's part of it; `row` is in local coordinates. */
    virtual int  gutterWidth() const;
    virtual void paintGutter(UIPaintContext &ctx, const UIRect &row, int line);
    /* The roles of a line and whether the selection shows: input roles,
     * the selection only with the focus. */
    virtual void lineStyle(int line, UITextLineView &v, bool *showSelection) const;
    /* Columns of `line` to mark (display column pairs appended to `out`,
     * int); none by default. */
    virtual void lineMarks(int line, CoreArray *out);
    /* The problems to mark in `line` (UIProblemSpan appended to `out`, by
     * their first column); none by default. */
    virtual void lineProblems(int line, CoreArray *out);
    /* The text role of each display column of `line` (UIRole appended to
     * `out`, at least `columns` of them, or none for the plain color). */
    virtual void lineColors(int line, int columns, CoreArray *out);
    /* The guides of `line` (-1: a row below the text): display columns of
     * indent guides and of matched braces (int appended to `guides`,
     * `braces`), and the right margin's column (-1: none); none by
     * default. */
    virtual void lineGuides(int line, CoreArray *guides, CoreArray *braces, int *margin);

    virtual UITextPos positionAt(int x, int y) const;
    virtual void      scrollToCursor();
    virtual void      onTextChanged(const UITextChange &change);

private:
    UIScrollBar *_vbar;
    UIScrollBar *_hbar;
    UIScroller   _down;         /* units from the first line's top */
    UIScroller   _across;       /* units from the first column's left */
    bool         _reveal;       /* bring the cursor into view once laid out */
    bool         _center;       /* ... in the middle of the view (centerCursor) */
    int          _centerBelow;  /* ... the row so many below its */
    bool         _barsWhenNeeded;
    bool         _showV;        /* the bars shown */
    bool         _showH;
    bool         _whitespaces;  /* shown */
    const UITextRows *_rows;
    UILineWidths _widths;
    CoreArray    _decoded;      /* uint32_t: a line being painted */
    CoreArray    _marks;        /* int: the marks of a line being painted */
    CoreArray    _problems;     /* UIProblemSpan: the problems of a line being painted */
    CoreArray    _colors;       /* UIRole: the colors of a line being painted */
    CoreArray    _lineSels;     /* int pairs: the selections of a line being painted */
    CoreArray    _lineCursors;  /* int: the cursors' columns on a line being painted */
    CoreArray    _blanks;       /* int: columns of shown whitespaces of a line being painted */
    CoreArray    _guides;       /* int: its indent guides' columns */
    CoreArray    _braces;       /* int: its matched braces' columns */

    /* The roles of the shown whitespaces over the line's colors (v's fg where it has none). */
    void colorBlanks(UITextLineView *v);
    /* The colors of v's `len` characters, its fg where it has none; the line's colors. */
    UIRole *ownColors(UITextLineView *v);
    /* " ..." after v's text (`columns` decoded at most), in EDITOR_FOLDED. */
    void appendFolded(UITextLineView *v, int columns);

    void lineSelections(int line, int len, bool showSelection, UITextLineView *v);

    void   placeBars();
    void   reveal(bool smooth);
    void   decodeLine(int line, int columns);
    void   decodeText(CoreStr text, int columns);
    /* The widest row in columns: the text's lines' and the inserted rows'. */
    int    widest();
    void   paintInserted(UIPaintContext &ctx, int row, CoreStr text, const UIRect &at,
                         UIRect gutter, int shown, UITextLineView &v);
    virtual void scrollerMoved(UIScroller &scroller);
};

#endif /* UI_WIDGETS_TEXT_AREA_H */
