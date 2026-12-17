/*
 * ui/widgets/UICodeEditor.h - The code editor view (MultilineTextEditor,
 * spec §4.3 and §5; 04 §2; D-040): a text area on the editor's text model
 * with the behaviour of a code editor. No IDE concept lives here: files,
 * languages, breakpoints and diagnostics reach it through interfaces the
 * IDE implements (breakpoints: LineHighlight marks and GutterListener).
 *
 * Shows: line numbers in a gutter (the current line's apart) with a
 * column of marks at their left (breakpoints, the debugger's stop) and,
 * when a language gives them, notes of lines at their right, the line
 * with the cursor highlighted, tabs to their stops, the selection also
 * without the focus, the syntax colors of a lexer (UITextLexer; only the
 * lines shown are lexed, from the states kept per line, UILineStates),
 * the meaning of names when a language knows it (UITextNames), and the
 * problems a language finds in lines (LineProblems: a compiler's errors
 * and warnings), marked in the text and told by the tooltip over them and
 * by Ctrl+Q at the cursor; editor roles of the theme (EDITOR_*, GUTTER_*,
 * SYNTAX_*, DIAG_ERROR and DIAG_WARNING).
 *
 * Assistance from a language service (UICodeAssist, D-047): completion
 * (UICompletionPopup) opens by itself when a name starts being typed and
 * after '.', "->" and "::", and with Ctrl+Space (UI_COMMAND_COMPLETE);
 * resting the pointer on a name shows its documentation as a tooltip, and
 * Ctrl+Q (UI_COMMAND_DOCUMENTATION) shows that of the name at the cursor
 * (its declaration colored by the lexer); Ctrl+click goes to the
 * declaration of the name clicked. Parameter info, as IntelliJ's: while
 * the cursor is in the arguments of a call, a hint above the line shows
 * the signature with the parameter being typed in bold; it opens on
 * typing '(' or ',', after completing a function, and with Ctrl+P
 * (UI_COMMAND_PARAMETER_INFO); it follows the cursor and closes when the
 * cursor leaves the call, with Esc, a click or the focus going.
 *
 * Keys, besides those of every text area (UITextArea, UITextEdit): Tab
 * indents (a selection over several lines: its lines; otherwise blanks to
 * the next level at the cursor) and never moves the focus; Shift+Tab
 * outdents the selected lines (UITextEditor::indent, outdent); Enter
 * keeps the indentation of the line (auto-indent). Tabs are kept in the
 * text.
 * Mouse: a press on the gutter's numbers selects that line with its
 * break, and dragging selects whole lines (as VS Code); a click on its
 * marks' column (left of the numbers) is told to the gutter's listener (a
 * debugger toggles a breakpoint there); the right button there opens the
 * gutter's context menu, on that line. Resting the pointer on a line's
 * note shows what it means (LineNotes::noteTip). The pointer is an I-beam
 * over the text, a hand while Ctrl is held over a name that has a
 * declaration, and an arrow over the gutter.
 *
 * Options (properties: the IDE gives them from its settings, 04 §2): the
 * tab size, the indent (the columns of a level), indentation of tabs and
 * spaces or of spaces only, auto-indent, line numbers, whitespaces shown
 * (UITextArea), indent guides (a line at each level of a line's
 * indentation; a blank line takes the shallower of the lines around it),
 * the right margin's guide, and the matched brace: the bracket at the
 * cursor (or just before it) and the one that matches it, of the same
 * kind, outside the lexer's comments and strings, are marked; they are
 * looked for when the cursor or the text changed, up to
 * UICodeScan::MAX_LINES lines away.
 *
 * Extend selection (UI_COMMAND_EXTEND_SELECTION, Ctrl+W, IntelliJ's; D-081)
 * grows every selection to the smallest range of code around it
 * (UICodeScan::extend: the word, the string, the statement, the lines, what
 * the brackets hold, the brackets...); Shrink selection
 * (UI_COMMAND_SHRINK_SELECTION, Ctrl+Shift+W) goes back the same steps,
 * while the selections are still those it left (a move or an edit forgets
 * them).
 *
 * Code folding (D-119, IntelliJ's): with a language's folder (setFolder),
 * the blocks it finds can be folded (UICodeFolds): the gutter's last
 * column marks where each starts (setShowFoldingOutline), a click there
 * folds or unfolds it; a folded block shows as "..." after its first
 * line, and its lines are skipped by the cursor's moves. Expand and
 * Collapse (UI_COMMAND_EXPAND_REGION, UI_COMMAND_COLLAPSE_REGION) act on
 * the block at the cursor (Collapse: the innermost unfolded one around
 * it, the cursor going to its first line's end), Expand all and Collapse
 * all (UI_COMMAND_EXPAND_ALL_REGIONS, UI_COMMAND_COLLAPSE_ALL_REGIONS) on
 * every one. A cursor put in folded lines (a search, a jump, an edit)
 * unfolds them. A press on a folded line's number selects its block.
 *
 * Inline expansions (D-121): a language's insertions (setInserts: what an
 * #include or an embed puts in) are marked in the same column; a click
 * there, or Expand on its line, opens the text it puts in after the line
 * (UITextInserts), read-only on its own background, colored by the lexer
 * when it is source; Collapse closes it. Those open follow the language
 * (each insertion's text again, gone when it is no longer there).
 *
 * Limits: one font; no wrapping. Sized for source code (D-040): tens of
 * thousands of lines. Folds and expansions are not kept when the document
 * closes; an expansion's lines are not selected, searched or copied.
 * Ownership: as UITextArea. Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_CODE_EDITOR_H
#define UI_WIDGETS_CODE_EDITOR_H

#include "ui/UITooltips.h"
#include "ui/text/UIChangedLines.h"
#include "ui/text/UICodeAssist.h"
#include "ui/text/UICodeFolds.h"
#include "ui/text/UICodeScan.h"
#include "ui/text/UITextInserts.h"
#include "ui/text/UILineStates.h"
#include "ui/text/UITextLexer.h"
#include "ui/text/UITextNames.h"
#include "ui/text/UITextSearch.h"
#include "ui/widgets/UITextArea.h"

class UIMenu;

class UICompletionPopup;

class UICodeEditor : public UITextArea, private UICodeKinds {
public:
    UICodeEditor();
    virtual ~UICodeEditor();

    enum {
        DEFAULT_TAB_WIDTH = 4,
        MAX_TAB_WIDTH = 16,
        GUIDE_SEARCH_LINES = 100   /* how far a blank line looks for its neighbours */
    };

    void setTabWidth(int width);   /* 1..MAX_TAB_WIDTH */
    int  tabWidth() const { return editor().tabWidth(); }
    void setIndentWidth(int width);   /* 1..MAX_TAB_WIDTH */
    int  indentWidth() const { return editor().indentWidth(); }
    void setIndentWithTabs(bool tabs) { _indentWithTabs = tabs; }
    bool indentWithTabs() const { return _indentWithTabs; }
    void setShowLineNumbers(bool show);
    bool showLineNumbers() const { return _lineNumbers; }
    void setAutoIndent(bool on) { _autoIndent = on; }
    bool autoIndent() const { return _autoIndent; }
    void setShowIndentGuides(bool show);
    bool showIndentGuides() const { return _indentGuides; }
    /* The right margin's guide left of display column `column` (0: none). */
    void setRightMargin(int column);
    int  rightMargin() const { return _rightMargin; }
    void setHighlightMatchedBrace(bool on);
    bool highlightMatchedBrace() const { return _matchBraces; }
    /* The matched braces at the cursor now (`at` the cursor's, `match` its
     * pair); false when there are none. */
    bool matchedBraces(UITextPos *at, UITextPos *match);

    /* Colors the text with `lexer` (not owned; NULL: plain text). */
    void               setLexer(const UITextLexer *lexer);
    const UITextLexer *lexer() const { return _lexer; }
    /* Colors names by their meaning (not owned; NULL: the lexer's guess
     * only). Call namesChanged() when the answers change. */
    void               setNames(const UITextNames *names);
    const UITextNames *names() const { return _names; }
    void               namesChanged() { invalidate(); }
    /* Finds the blocks that fold with `folder` (not owned; NULL: none), from the lexer's
     * tokens; every block unfolds. */
    void                setFolder(const UITextFolder *folder);
    const UITextFolder *folder() const { return _folder; }
    /* The fold markers in the gutter (folding stays: the commands). */
    void                setShowFoldingOutline(bool show);
    bool                showFoldingOutline() const { return _foldingOutline; }
    /* The blocks, brought up to the text. */
    const UICodeFolds  &folds();
    /* Folds or unfolds the block that starts on `line` (from 0), or else opens or closes its
     * insertion; false when it has neither. */
    bool                toggleFold(int line);

    /* Lines whose lexer state is known (measurements, tests). */
    int                lexedLines() const { return _states.known(); }

    /* Lines shown in their own colors (a debugger's stop), over the
     * current line's background; replaces the earlier ones. They are line
     * numbers (from 0): edits do not move them. */
    struct LineHighlight {
        int    line;
        UIRole fg, bg;
    };
    void setLineHighlights(const LineHighlight *lines, int count);
    int  lineHighlightCount() const { return (int)_highlights.count; }

    /* Marks in the gutter (breakpoints, a debugger's stop), those of a
     * line's entries together; replaces the earlier ones. Line numbers
     * from 0, as highlights. */
    struct GutterMark {
        int      line;
        unsigned marks;   /* UIGutterMark flags */
    };
    void     setGutterMarks(const GutterMark *marks, int count);
    int      gutterMarkCount() const { return (int)_gutterMarks.count; }
    /* The gutter's marks of `line` (from 0). */
    unsigned gutterMarks(int line) const;

    /* Told of clicks on the gutter's marks' column (a debugger). */
    class GutterListener {
    public:
        virtual ~GutterListener();
        /* The left button pressed on the marks of `line` (from 0). */
        virtual void gutterClicked(UICodeEditor *editor, int line) = 0;
    };
    /* Notes of lines in a column of the gutter, right of the numbers (a
     * language's count of each line: the T-states of Z51's code). */
    class LineNotes {
    public:
        virtual ~LineNotes();
        /* The column's width in characters (0: no column). */
        virtual int  noteChars() const = 0;
        /* `line`'s note (from 0), ASCII, into `out`; false: none. */
        virtual bool lineNote(int line, char *out, size_t size) const = 0;
        /* What `line`'s note means, the tooltip over it; false: none. */
        virtual bool noteTip(int line, UIString *out) const = 0;
    };
    /* `notes` (not owned; NULL: none). */
    void       setLineNotes(const LineNotes *notes);
    const LineNotes *lineNotes() const { return _lineNotes; }

    /* A problem a language finds in a line: bytes [begin, end) of it (an end past the line's
     * text marks columns after it), its severity and its message. */
    struct Problem {
        int               begin, end;
        UIProblemSeverity severity;
        const char       *text;
    };
    /* The problems of lines (a compiler's messages, as the IDE's analysis gives them). */
    class LineProblems {
    public:
        virtual ~LineProblems();
        /* `line`'s problems (from 0), by begin; valid while the lines stay as they are. */
        virtual int     problemCount(int line) const = 0;
        virtual Problem problem(int line, int i) const = 0;
    };
    /* `problems` (not owned; NULL: none). */
    void                setProblems(const LineProblems *problems);
    const LineProblems *problems() const { return _problems; }
    /* The messages of the problems at `pos`, a line each, into `out`; false: none there. */
    bool                problemsAt(UITextPos pos, UIString *out) const;

    /* What lines put in from elsewhere (an #include's file), shown after them on demand. */
    class LineInserts {
    public:
        virtual ~LineInserts();
        /* The text `line` (from 0, its text `lineText`) puts in, and whether it is source (in
         * the editor's language); false: none, or `line` is not as it was. */
        virtual bool lineInsert(int line, CoreStr lineText, CoreStr *text,
                                bool *source) const = 0;
        /* The problems of line `index` (from 0) of the text `line` puts in, by begin, as
         * LineProblems'; none by default. */
        virtual int     insertProblemCount(int line, int index) const;
        virtual Problem insertProblem(int line, int index, int i) const;
    };
    /* `inserts` (not owned; NULL: none); those open shown again from them. */
    void                setInserts(const LineInserts *inserts);
    const UITextInserts &inserts() const { return _inserts; }
    /* The cursor at `line`'s start, line `index` of its insertion opened, in the middle of the
     * view and marked (the selection's colors) until the cursor moves or the text changes (a
     * jump to a name declared there: the cursor does not go into an insertion); false:
     * `line` puts in none. */
    bool                showInserted(int line, int index);

    /* `listener` (not owned; NULL: none). With one, the gutter shows its
     * marks' column even while line numbers are hidden. */
    void            setGutterListener(GutterListener *listener);
    GutterListener *gutterListener() const { return _gutterListener; }

    /* Marks the matches of `search` (not owned; NULL: none) while shown. */
    void setSearch(UITextSearch *search);
    /* Replaces every match of `search` with its replacement as one undo
     * step; returns how many. */
    int  replaceAll(UITextSearch &search, const char *with, size_t withLength);

    /* Whether line `line` differs from its text when markUnchanged() was called (the IDE
     * calls it when the file is read and saved; UIChangedLines). */
    bool lineChanged(int line) const { return _changed.changed(buffer(), line); }
    void markUnchanged() { _changed.reset(buffer()); }
    /* What Strip trailing spaces on Save takes. */
    enum StripSpaces { STRIP_NONE, STRIP_CHANGED, STRIP_ALL };
    /* The save actions (IntelliJ's), as one undo step: the spaces and tabs
     * at the ends of the lines `strip` says go, but on lines with a
     * cursor; with `finalNewline` a line break goes after the last line
     * if it has text. The cursors stay where they were. Returns how many
     * edits were made. */
    int  cleanUpForSave(StripSpaces strip, bool finalNewline);
    /* Puts the cursor at `line`, display `column` (both from 0, clamped)
     * and shows it: a jump's (IntelliJ's), in the middle of the view unless
     * it is shown already (centerCursor). */
    void goTo(int line, int column);

    /* What completes and documents names (not owned; NULL: nothing). */
    void          setAssist(UICodeAssist *assist);
    UICodeAssist *assist() const { return _assist; }
    /* Opens the completion popup for the word at the cursor (asked for:
     * a single candidate is inserted at once). */
    void               complete();
    /* The completion popup while it shows, or NULL. */
    UICompletionPopup *completion() const { return _completion; }
    /* Shows the documentation of the name at the cursor as a tooltip. */
    void               showDocumentation();
    /* Shows `content` as a tooltip under the name at the cursor (or the
     * cursor), until a key or the pointer moves on. */
    void               showTip(const UITooltipContent &content);
    /* Shows the parameter info of the call at the cursor (`open`), or
     * updates the one shown (closes it outside a call). */
    void               updateParameterInfo(bool open);
    /* The parameter info while it shows, or NULL. */
    UITooltipWidget   *parameterInfo() const { return _hint; }
    /* The parameter info `hint` was deleted (with the root). */
    void               hintGone(UITooltipWidget *hint);
    /* Replaces the bytes of `start`'s line from it to the cursor (or to the
     * end of the word there, `wholeWord`) with `text` as typed text (one
     * undo step), and puts the cursor `caret` bytes into it. */
    void insertCompletion(UITextPos start, bool wholeWord, const char *text, int caret);
    /* The popup `popup` closed (UICompletionPopup). */
    void completionClosed(UICompletionPopup *popup);

    /* The tokens of `line` as the lexer gives them (none without a lexer). */
    void lineTokens(int line, CoreArray *tokens);

    /* What the debugger reads at the cursor (IntelliJ's): the selection when it is on one
     * line, else the name at (or just before) the cursor with the members before it
     * ("ship->pos.x"); false when there is none. */
    bool cursorExpression(UIString *out) const;
    /* Where a group of context commands shows: the menu over the text, or over the gutter. */
    enum ContextPlace { CONTEXT_TEXT, CONTEXT_GUTTER };
    /* Commands the context menu at `place` offers (over the text: after the text's own), as a
     * group (a separator between groups; `ids` kept, not copied): the IDE's (Go to
     * declaration, Add to Watches; over the gutter, a breakpoint's and what the gutter
     * shows). `whenEnabled`: only those that can run then are in the menu (IntelliJ leaves
     * out what does not apply there: Add to Watches outside a name). A right click on the
     * gutter puts the cursor on its line first, as one on the text puts it there. */
    void addContextCommands(const char *const *ids, int count, ContextPlace place = CONTEXT_TEXT,
                            bool whenEnabled = false);

    virtual void paint(UIPaintContext &ctx);
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual PlatCursor cursorAt(int x, int y) const;
    virtual void onFocusChanged(bool focused);
    virtual void layout();
    virtual bool tooltipContentAt(int x, int y, UITooltipContent *out, UIRect *area) const;
    virtual UIWidget *tooltipPopupAt(int x, int y, UITooltipContent *below, UIRect *area) const;
    /* The text's commands, then the groups added (a click outside the selection puts the
     * cursor there first, as IntelliJ's). */
    virtual bool onContextMenu(int x, int y, bool keyboard);
    virtual bool focusCommandState(UICommandId id, bool *enabled) const;
    virtual void runFocusCommand(UICommandId id);
    /* The name at `pos` (bytes [*begin, *end) of its line); false if none. */
    bool nameAt(UITextPos pos, int *begin, int *end) const;
    /* Where the last tooltip it gave is about (the start of its name; the pointer's place, the
     * cursor's): what a key that hid it acts on (F1: its help). */
    UITextPos lastTipAt() const { return _lastTip; }

protected:
    virtual int  gutterWidth() const;
    virtual void paintGutter(UIPaintContext &ctx, const UIRect &row, int line);
    virtual void lineStyle(int line, UITextLineView &v, bool *showSelection) const;
    virtual void lineMarks(int line, CoreArray *out);
    virtual void lineProblems(int line, CoreArray *out);
    virtual void lineColors(int line, int columns, CoreArray *out);
    virtual void lineGuides(int line, CoreArray *guides, CoreArray *braces, int *margin);
    virtual void onTextChanged(const UITextChange &change);
    virtual bool foldedAfter(int line) const;
    virtual void showCursors();
    virtual int  insertedColumns() const;
    virtual void insertedColors(int row, CoreStr text, int columns, CoreArray *out);
    virtual void insertedProblems(int row, CoreStr text, CoreArray *out);
    virtual void insertedStyle(int row, UITextLineView &v) const;

private:
    struct ContextGroup {
        const char *const *ids;
        int                count;
        ContextPlace       place;
        bool               whenEnabled;
    };

    UITextSearch      *_search;
    UICodeAssist      *_assist;
    UICompletionPopup *_completion;
    UITooltipWidget   *_hint;
    const UITextLexer *_lexer;
    const UITextNames *_names;
    mutable UILineStates _states;   /* a cache: also read by const queries */
    const UITextFolder *_folder;
    UICodeFolds        _folds;
    bool               _foldingOutline;
    UITextInserts      _inserts;    /* over _folds */
    const LineInserts *_lineInserts;
    mutable int        _markLine;   /* showInserted's line, -1: none (once the cursor moves) */
    int                _markIndex;
    UITextPos          _markCursor;   /* the cursor then */
    CoreArray          _tokens;   /* UIToken: of a line being painted */
    CoreArray          _kinds;    /* uint8_t per byte: of a line being painted */
    CoreArray          _highlights;   /* LineHighlight */
    CoreArray          _gutterMarks;  /* GutterMark */
    GutterListener    *_gutterListener;
    const LineNotes   *_lineNotes;
    const LineProblems *_problems;
    CoreArray          _contextGroups;   /* ContextGroup */
    int                _lineDrag;     /* the line a drag on the numbers started at; -1 */
    bool _indentWithTabs;
    bool _lineNumbers;
    bool _autoIndent;
    bool _indentGuides;
    bool _matchBraces;
    int  _rightMargin;
    /* The matched braces of the cursor `_braceCursor`, until the text changes (`_bracesStale`). */
    bool      _bracesStale;
    UITextPos _braceCursor;
    UITextPos _braceAt[2];
    mutable UITextPos _lastTip;   /* lastTipAt */
    int       _braceCount;
    UIChangedLines _changed;
    /* Extend selection's steps: the selections before each (UITextSelection, `_extendCounts`
     * of them per step: int), and those the last step left. */
    CoreArray _extendSteps;
    CoreArray _extendCounts;
    CoreArray _extended;

    /* The kind of every byte of `line` (`text`) into `out` (none without a lexer); with
     * `names`, a name's as its meaning colors it. */
    void lineKinds(int line, CoreStr text, bool names, CoreArray *out);
    void tokenKinds(CoreStr text, CoreArray *out) const;
    void columnRoles(CoreStr text, const uint8_t *kind, bool inactive, int columns,
                     CoreArray *out) const;
    /* Finds the matched braces again if the cursor or the text changed. */
    void updateBraces();
    /* UICodeKinds: the lexer's kinds, for UICodeScan. */
    virtual const UITextBuffer &codeText() const { return buffer(); }
    virtual void                codeKinds(int line, CoreArray *out);
    /* Extend and Shrink selection. */
    void extendSelection();
    void shrinkSelection();
    bool canShrink() const;
    /* Whether the selections are those of `list` (UITextSelection), `count` of them. */
    bool selectionsAre(const UITextSelection *list, int count) const;
    /* The selections become `count` of `list`, its last the primary. */
    void setSelections(const UITextSelection *list, int count);
    bool hasAssist() const { return _assist != NULL; }
    /* Folding: the commands, whether it folds, the fold marker of `line`. */
    bool canFold() const { return _folds.enabled() || _lineInserts != NULL; }
    bool showsFolds() const { return _foldingOutline && canFold(); }
    /* The text `line` puts in (NULL inserts or none: false). */
    bool lineInsert(int line, CoreStr *text, bool *source) const;
    /* Opens or closes `line`'s insertion; false: it has none. */
    bool toggleInsert(int line, bool open);
    void expandRegion();
    void collapseRegion();
    void expandAllRegions();
    void collapseAllRegions();
    /* After folding: the rows again, `top` (the view's before) first in the view again, the
     * primary cursor out of hidden lines (to the end of its row's line; the other cursors
     * go) and then shown, only if it moved. */
    void foldsChanged(const ViewTop &top);
    UIGutterFold foldMark(int line) const;
    bool canComplete() const { return _assist != NULL && !readOnly(); }
    bool always() const { return true; }
    void openParameterInfo() { updateParameterInfo(true); }
    struct CodeCommand;
    static const CodeCommand CODE_COMMANDS[];
    static const CodeCommand *codeCommand(UICommandId id);
    /* The display columns of `line`'s indentation, or -1 if the line is blank. */
    int  indentColumns(int line) const;

    int  digits() const;
    /* The context groups of `place` into `menu` (UIMenu; a separator before each that adds
     * something, but the first when `first`). */
    void addContextGroups(UIMenu *menu, ContextPlace place, bool first) const;
    /* Whether the token at `pos` may name a value (not a keyword, a number, a comment...). */
    bool valueTokenAt(UITextPos pos) const;
    /* The tooltip over the gutter's notes' column at (x, y); false when not there. */
    bool noteTipAt(int x, int y, UITooltipContent *out, UIRect *area) const;
    /* Selects lines `anchor` to `to` whole, the cursor at `to`'s side. */
    void selectLines(int anchor, int to);
    /* Where line `line` starts; past the last line, the text's end. */
    UITextPos lineStart(int line) const;
    bool editKey(const UIKeyEvent &e);
    /* Whether typing `codepoint` (just inserted) starts completing. */
    bool startsCompletion(uint32_t codepoint) const;
    /* The syntax colors of `content`'s code (its lexer's). */
    void colorCode(UITooltipContent *content) const;
    /* What a tooltip at `pos` tells: the problems there, then the name's documentation;
     * the bytes [*begin, *end) of the line it is about. False: nothing. */
    bool tipAt(UITextPos pos, UITooltipContent *out, int *begin, int *end) const;
    /* tipAt's of inserted row `row` at display column `column`: [*begin, *end) its display
     * columns. */
    bool insertedTipAt(int row, int column, UITooltipContent *out, int *begin, int *end) const;
    bool expressionAt(UITextPos pos, UIString *out, int *begin, int *end) const;
    /* Problem `i` of `line` as display columns. */
    UIProblemSpan problemSpan(int line, int i) const;
    /* The messages of the problems of inserted row `row` at display column `column`, a line
     * each, into `out`; false: none there. */
    bool insertedProblemsAt(int row, int column, UIString *out) const;
    void closeParameterInfo();
};

#endif /* UI_WIDGETS_CODE_EDITOR_H */
