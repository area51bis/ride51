/*
 * ui/text/UITextEditor.h - Editing on the text model (04 §2, D-040): the
 * cursors and their selections, the moves, the edits, undo and redo. One
 * implementation for every text widget: single-line fields, text areas
 * and the code editor all edit through it.
 *
 * Several cursors: there is always at least one selection (a cursor and
 * the other end, its anchor; equal when nothing is selected). Moves and
 * edits act on every one of them at once: typing inserts at each cursor,
 * Backspace deletes before each one, Up moves each one up. Selections are
 * kept in text order and never overlap: when two meet after a move or an
 * edit they become one. One of them is the primary (the last one added,
 * the one a view keeps in sight).
 *
 * Edits go through the history (UITextHistory) as one group each, with
 * the selections before and after, so undo restores every cursor. Typing
 * and deleting bursts join (UITextHistory); a burst of typing ends where a
 * word ends, so undo takes back a word at a time.
 *
 * Positions are (line, byte column) (UITextBuffer). Moves step over whole
 * UTF-8 characters, and a line break is one character between lines.
 * Words are runs of letters, digits, '_' and any non-ASCII character.
 * Up and Down keep a goal display column (UITextColumns) for each cursor
 * while they move across shorter lines. With the rows of a view
 * (setRows: folded code), Up, Down and a new caret go by rows, over the
 * hidden lines, and a move that would end in hidden lines goes past them
 * (back: to the end of the line before them).
 *
 * Limits: all changes to the buffer must be made through this object (or
 * be followed by setText or clearSelections), since the selections do not
 * follow changes made elsewhere.
 *
 * Ownership: does not own the buffer or the history; both must outlive
 * it. Thread-safety: none.
 */
#ifndef UI_TEXT_TEXT_EDITOR_H
#define UI_TEXT_TEXT_EDITOR_H

#include "ui/text/UITextHistory.h"
#include "ui/text/UITextRows.h"

class UITextEditor {
public:
    /* Where a horizontal move goes from a cursor. */
    enum Move {
        MOVE_CHAR_BACK,
        MOVE_CHAR_FORWARD,
        MOVE_WORD_BACK,       /* start of this or the previous word */
        MOVE_WORD_FORWARD,    /* start of the next word */
        MOVE_LINE_START,
        MOVE_LINE_END,
        MOVE_TEXT_START,
        MOVE_TEXT_END,
        MOVE_COUNT
    };

    UITextEditor(UITextBuffer &buffer, UITextHistory &history);
    ~UITextEditor();

    UITextBuffer       &buffer() { return _buffer; }
    const UITextBuffer &buffer() const { return _buffer; }
    UITextHistory      &history() { return _history; }

    /* Replaces the whole text, forgets the history (the text counts as
     * saved) and leaves one cursor at `cursor` (clamped). */
    void setText(const char *text, size_t length, UITextPos cursor);

    /* ---- Selections ---- */
    int                    selectionCount() const { return (int)_selections.count; }
    const UITextSelection &selection(int index) const;
    const UITextSelection &primary() const { return selection(_primary); }
    int                    primaryIndex() const { return _primary; }
    UITextPos              cursor() const { return primary().cursor; }
    /* True if any selection selects text. */
    bool                   hasSelectedText() const;

    /* One selection only (positions clamped). */
    void select(UITextPos anchor, UITextPos cursor);
    /* Adds a selection, which becomes the primary. */
    void addSelection(UITextPos anchor, UITextPos cursor);
    void selectAll();
    /* The word at `at` (or the spaces there), the line with its break. */
    void selectWord(UITextPos at);
    void selectLine(UITextPos at);

    /* ---- Moves ---- */
    /* Where `how` goes from `from`. */
    UITextPos target(UITextPos from, Move how) const;
    /* Moves every cursor; with `extend` their selections grow, otherwise
     * a cursor with a selection only drops it when moving by a character
     * (Left goes to the selection's start, Right to its end). */
    void      move(Move how, bool extend);
    /* Moves every cursor `lines` up (< 0) or down, keeping its goal column. */
    void      moveLines(int lines, bool extend);

    /* ---- Edits ---- */
    /* Replaces every selection with `text` ('\n' breaks lines). */
    void insert(const char *text, size_t length, UITextHistory::Kind kind);
    /* A paste (IntelliJ's, VS Code's): with several cursors and `text` of as many lines (a
     * final line break left out), each cursor gets its line; otherwise as insert. */
    void paste(const char *text, size_t length);
    /* Deletes every selection; a cursor without one deletes up to where
     * `how` takes it. */
    void deleteTo(Move how);
    bool undo();
    bool redo();

    /* ---- Lines ---- */
    /* Breaks the line at every cursor (replacing the selections); with
     * `autoIndent` the new line starts with the old one's leading spaces
     * and tabs (those before the cursor). */
    void newLine(bool autoIndent);
    /* Tab: a selection over several lines indents its lines by one level
     * (the indent width); otherwise blanks to the next level go in at
     * every cursor. Blanks are tabs to each tab stop they reach, then
     * spaces (`useTabs`), or spaces only. */
    void indent(bool useTabs);
    /* Shift+Tab: the lines of every selection lose one level of
     * indentation. A line's indentation is made again from its width, as
     * indent makes blanks (`useTabs`), whatever it was made of. */
    void outdent(bool useTabs);
    /* The lines every selection covers go, their breaks with them (IntelliJ's Delete Line);
     * each cursor stays at its column on the line that comes up. */
    void deleteLines();
    /* Each selection's text again after it; a cursor without one, its line again below,
     * the cursor going down to the copy (IntelliJ's Duplicate Line or Selection). */
    void duplicate();
    /* The lines the selections cover go one line up (< 0) or down past their neighbour, the
     * selections with them (IntelliJ's Move Line Up/Down); false (nothing done) at the
     * text's first or last line. */
    bool moveLinesBy(int direction);

    /* ---- Carets (several cursors) ---- */
    /* A cursor more on the line above (< 0) or below every cursor, at its goal column
     * (IntelliJ's Clone Caret Above/Below); false at the text's first or last line. */
    bool addCaretsBy(int direction);
    /* Without selected text, the word at the primary cursor is selected; otherwise the next
     * occurrence of the primary selection's text after the last selection (wrapping) is
     * added as a selection (IntelliJ's Add Selection for Next Occurrence, match case).
     * False when there is no other. */
    bool addNextOccurrence();
    /* Every occurrence of the primary selection's text (or of the word at the cursor)
     * selected (IntelliJ's Select All Occurrences). */
    void selectAllOccurrences();
    /* Adds a cursor at `at`, or removes the one there when there are others (IntelliJ's
     * Alt+Shift+click). */
    void toggleCaret(UITextPos at);
    /* Back to the primary selection alone; false when it already was. */
    bool keepPrimary();

    /* Replaces each of `count` ranges (anchor: start, cursor: end; in text
     * order, apart) with its text, texts[offsets[i]..offsets[i + 1]), as
     * one undo group (Replace all). The selections keep their place in the
     * text; one inside a replaced range goes to the end of its new text. */
    void replaceEach(const UITextSelection *ranges, int count, const char *texts,
                     const size_t *offsets);

    /* What a copy takes: one selection's text; with several cursors, each one's, one per
     * line (a cursor without selected text: its line), so a paste gives each its own. */
    void appendSelectedText(CoreStrBuf *out) const;

    /* ---- Characters ---- */
    /* The character at `pos`: '\n' at the end of a line but the last, 0 at
     * the end of the text. */
    uint32_t  charAt(UITextPos pos) const;
    UITextPos next(UITextPos pos) const;
    UITextPos prev(UITextPos pos) const;
    static bool isWordChar(uint32_t cp);

    /* The rows the text shows in (not owned; NULL: a line a row). */
    void      setRows(const UITextRows *rows) { _rows = rows; }
    /* Display columns (UITextColumns) with this editor's tab width. */
    void      setTabWidth(int width) { _tabWidth = width; }
    int       tabWidth() const { return _tabWidth; }
    /* The columns of one level of indentation (indent, outdent). */
    void      setIndentWidth(int width) { _indentWidth = width; }
    int       indentWidth() const { return _indentWidth; }
    int       column(UITextPos pos) const;
    UITextPos atColumn(int line, int column) const;

private:
    UITextBuffer  &_buffer;
    UITextHistory &_history;
    CoreArray      _selections;   /* UITextSelection, in text order */
    CoreArray      _goals;        /* int per selection: goal display column, -1 = none */
    CoreArray      _ranges;       /* UITextSelection: ranges of the edit being made */
    CoreArray      _pieces;       /* Piece: the text of each range, in _texts */
    CoreStrBuf     _texts;
    CoreArray      _lines;        /* LineEdit: lines of a line command */
    CoreArray      _undone;       /* UITextSelection: given back by undo and redo */
    const UITextRows *_rows;
    int            _primary;
    int            _tabWidth;
    int            _indentWidth;

    UITextEditor(const UITextEditor &);
    UITextEditor &operator=(const UITextEditor &);

    UITextSelection &at(int index);
    /* The line `lines` rows from `line`: -1 before the first, lineCount() past the last. */
    int              lineBy(int line, int lines) const;
    /* `to`, where a move from `from` goes, out of hidden lines (setRows). */
    UITextPos        shown(UITextPos from, UITextPos to) const;
    int             &goal(int index);
    void             clearGoals();
    /* Sorts the selections and joins those that overlap or meet. */
    void             normalize();
    struct Shift;
    struct Piece {
        size_t at;       /* in _texts */
        size_t length;
    };
    struct LineEdit {
        int    line;
        int    removed;   /* bytes replaced at the start */
        int    added;     /* by these, from _texts */
        size_t at;
    };

    void             selectionRanges();
    void             sameText(const char *text, size_t length);
    void             nextPiece();
    void             endPiece();
    /* Replaces every range of _ranges (one per selection) with its piece
     * of _texts, as one history group; the cursors go to the end of the
     * new text. */
    void             replaceRanges(UITextHistory::Kind kind);
    /* The lines the selections cover into _lines, each once, in order. */
    void             collectLines();
    /* _lines as runs of consecutive lines: first and last of each, into `out` (int pairs). */
    void             lineBlocks(CoreArray *out);
    /* Lines [first, last] as text, without the last one's break, appended to `out`. */
    void             appendLines(int first, int last, CoreStrBuf *out) const;
    /* Replaces `ranges` with `texts` (UITextPiece offsets) as one group, then puts back
     * `selections` moved down `lines` lines (columns clamped). */
    void             replaceKeeping(const CoreArray &ranges, const CoreStrBuf &texts,
                                    const CoreArray &offsets, const CoreArray &selections,
                                    int lines);
    /* Applies the edits of _lines at the starts of their lines, and moves
     * the selections with them. */
    void             editLineStarts();
    /* The indentation of the selections' lines `levels` levels deeper (< 0: shallower). */
    void             reindentLines(int levels, bool useTabs);
    /* Blanks from display column `from` to `to` (see indent), appended. */
    void             appendBlanks(CoreStrBuf *out, int from, int to, bool useTabs) const;
    UITextPos        shifted(UITextPos pos) const;
    void             restore(const CoreArray &selections);
    UITextPos        wordBack(UITextPos from) const;
    UITextPos        wordForward(UITextPos from) const;
    UITextPos        lineStart(UITextPos from) const;
    UITextPos        lineEnd(UITextPos from) const;
    UITextPos        textStart(UITextPos from) const;
    UITextPos        textEnd(UITextPos from) const;

    /* Where each move goes, in the order of Move. */
    static UITextPos (UITextEditor::*const MOVES[MOVE_COUNT])(UITextPos) const;
};

#endif /* UI_TEXT_TEXT_EDITOR_H */
