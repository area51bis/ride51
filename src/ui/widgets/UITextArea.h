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
 * tab width (a plain area turns them into spaces as they come in).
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

    /* The first line and column shown (maybe in part). */
    int  firstLine() const;
    int  firstColumn() const;
    /* Scrolls the view there at once (clamped); the cursor does not move. */
    void scrollTo(int line, int column);
    /* A jump's view (IntelliJ's): the cursor's line in the middle of the view, unless it is
     * shown already (not on the first or last line shown); at once, or once laid out. */
    void centerCursor();
    /* Lines and columns shown whole. */
    int  visibleLines() const;
    int  visibleColumns() const;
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
     * `out`, at least `columns` of them, or none for the plain colour). */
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
    bool         _barsWhenNeeded;
    bool         _showV;        /* the bars shown */
    bool         _showH;
    bool         _whitespaces;  /* shown */
    UILineWidths _widths;
    CoreArray    _decoded;      /* uint32_t: a line being painted */
    CoreArray    _marks;        /* int: the marks of a line being painted */
    CoreArray    _problems;     /* UIProblemSpan: the problems of a line being painted */
    CoreArray    _colors;       /* UIRole: the colours of a line being painted */
    CoreArray    _lineSels;     /* int pairs: the selections of a line being painted */
    CoreArray    _lineCursors;  /* int: the cursors' columns on a line being painted */
    CoreArray    _blanks;       /* int: columns of shown whitespaces of a line being painted */
    CoreArray    _guides;       /* int: its indent guides' columns */
    CoreArray    _braces;       /* int: its matched braces' columns */

    /* The roles of the shown whitespaces over the line's colours (v's fg where it has none). */
    void colorBlanks(UITextLineView *v);

    void lineSelections(int line, int len, bool showSelection, UITextLineView *v);

    void   syncBars();
    void   placeBars();
    void   reveal(bool smooth);
    void   decodeLine(int line, int columns);
    virtual void scrollerMoved(UIScroller &scroller);
};

#endif /* UI_WIDGETS_TEXT_AREA_H */
