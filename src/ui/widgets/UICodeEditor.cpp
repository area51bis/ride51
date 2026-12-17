#include "ui/widgets/UICodeEditor.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"
#include "ui/text/UINameMatch.h"
#include "ui/text/UITextColumns.h"
#include "ui/text/UITokenStyle.h"
#include "ui/widgets/UICompletionPopup.h"
#include "ui/widgets/UIPopupMenu.h"

#include <string.h>

enum { MIN_DIGITS = 3 };

UICodeAssist::~UICodeAssist()
{
}

UIWidget *UICodeAssist::valueView(const char *expression)
{
    CORE_UNUSED(expression);
    return NULL;
}

bool UICodeAssist::describeInserted(int line, CoreStr text, const UIToken *tokens, int count,
                                    int column, UITooltipContent *out)
{
    CORE_UNUSED(line);
    CORE_UNUSED(text);
    CORE_UNUSED(tokens);
    CORE_UNUSED(count);
    CORE_UNUSED(column);
    CORE_UNUSED(out);
    return false;
}

/* The parameter info: a tooltip box the editor keeps up while typing; it
 * tells the editor when it is deleted with the root. */
class UICodeEditorHint : public UITooltipWidget {
public:
    UICodeEditorHint(UICodeEditor *editor, const UITooltipContent &content)
        : UITooltipWidget(content), _editor(editor)
    {
    }
    virtual ~UICodeEditorHint()
    {
        if (_editor) {
            _editor->hintGone(this);
        }
    }
    void detach() { _editor = NULL; }

private:
    UICodeEditor *_editor;
};

UICodeEditor::UICodeEditor()
    : UITextArea(0), _search(NULL), _assist(NULL), _completion(NULL), _hint(NULL), _lexer(NULL),
      _names(NULL), _folder(NULL), _foldingOutline(true), _inserts(_folds), _lineInserts(NULL),
      _markLine(-1), _markIndex(0), _markCursor(uiTextPos(0, 0)),
      _gutterListener(NULL),
      _lineNotes(NULL), _problems(NULL), _lineDrag(-1),
      _indentWithTabs(false),
      _lineNumbers(true),
      _autoIndent(true),
      _indentGuides(false),
      _matchBraces(false),
      _rightMargin(0),
      _bracesStale(true),
      _braceCursor(uiTextPos(-1, -1)), _lastTip(uiTextPos(0, 0)),
      _braceCount(0)
{
    core_array_init(&_tokens, sizeof(UIToken));
    core_array_init(&_kinds, sizeof(uint8_t));
    core_array_init(&_highlights, sizeof(LineHighlight));
    core_array_init(&_gutterMarks, sizeof(GutterMark));
    core_array_init(&_contextGroups, sizeof(ContextGroup));
    core_array_init(&_extendSteps, sizeof(UITextSelection));
    core_array_init(&_extendCounts, sizeof(int));
    core_array_init(&_extended, sizeof(UITextSelection));
    setKeepsTabs(true);
    mutableEditor().setTabWidth(DEFAULT_TAB_WIDTH);
    verticalBar()->setBackground(UI_ROLE_EDITOR_BG);
    horizontalBar()->setBackground(UI_ROLE_EDITOR_BG);
    _folds.setLanguage(NULL, NULL, buffer());
    setRows(&_inserts);
}

UICodeEditor::~UICodeEditor()
{
    if (_completion) {
        _completion->close();
    }
    closeParameterInfo();
    core_array_fini(&_tokens);
    core_array_fini(&_kinds);
    core_array_fini(&_highlights);
    core_array_fini(&_gutterMarks);
    core_array_fini(&_contextGroups);
    core_array_fini(&_extendSteps);
    core_array_fini(&_extendCounts);
    core_array_fini(&_extended);
}

void UICodeEditor::setLineHighlights(const LineHighlight *lines, int count)
{
    core_array_clear(&_highlights);
    if (count > 0) {
        memcpy(core_array_push_n(&_highlights, (size_t)count), lines,
               (size_t)count * sizeof(LineHighlight));
    }
    invalidate();
}

void UICodeEditor::setGutterMarks(const GutterMark *marks, int count)
{
    core_array_clear(&_gutterMarks);
    if (count > 0) {
        memcpy(core_array_push_n(&_gutterMarks, (size_t)count), marks,
               (size_t)count * sizeof(GutterMark));
    }
    invalidate();
}

unsigned UICodeEditor::gutterMarks(int line) const
{
    unsigned marks = 0;
    size_t i;
    for (i = 0; i < _gutterMarks.count; i++) {
        const GutterMark *m = CORE_ARRAY_AT(&_gutterMarks, GutterMark, i);
        marks |= m->line == line ? m->marks : 0u;
    }
    return marks;
}

UITextPos UICodeEditor::lineStart(int line) const
{
    int last = lineCount() - 1;
    return line <= last ? uiTextPos(line, 0)
                        : uiTextPos(last, editor().buffer().lineLength(last));
}

/* A folded line's block with it. */
void UICodeEditor::selectLines(int anchor, int to)
{
    if (to >= anchor) {
        select(lineStart(anchor), lineStart(_folds.rowEnd(to) + 1));
    } else {
        select(lineStart(_folds.rowEnd(anchor) + 1), lineStart(to));
    }
}

/* An arrow over the gutter; over the text its I-beam, or a hand while
 * Ctrl is held over a name Ctrl+click would go to the declaration of. */
PlatCursor UICodeEditor::cursorAt(int x, int y) const
{
    const UIScreen *s = screen();
    UITextPos pos;
    UIRect    cell;
    int       a, b;
    if (x < textRect().x) {
        return PLAT_CURSOR_ARROW;
    }
    if (!_assist || !s || !(s->modifiers() & PLAT_MOD_CTRL) || !textRect().contains(x, y)) {
        return UITextArea::cursorAt(x, y);
    }
    pos = positionAt(x, y);
    cell = cellRect(pos);
    if (x >= cell.x && x < cell.right() && y >= cell.y && y < cell.bottom() &&
        nameAt(pos, &a, &b) && _assist->hasDeclaration(uiTextPos(pos.line, a))) {
        return PLAT_CURSOR_HAND;
    }
    return UITextArea::cursorAt(x, y);
}

UICodeEditor::GutterListener::~GutterListener() {}

UICodeEditor::LineNotes::~LineNotes() {}

UICodeEditor::LineProblems::~LineProblems() {}

UICodeEditor::LineInserts::~LineInserts() {}

int UICodeEditor::LineInserts::insertProblemCount(int line, int index) const
{
    CORE_UNUSED(line);
    CORE_UNUSED(index);
    return 0;
}

UICodeEditor::Problem UICodeEditor::LineInserts::insertProblem(int line, int index, int i) const
{
    Problem p;
    CORE_UNUSED(line);
    CORE_UNUSED(index);
    CORE_UNUSED(i);
    memset(&p, 0, sizeof(p));
    return p;
}

void UICodeEditor::setLineNotes(const LineNotes *notes)
{
    _lineNotes = notes;
    invalidate();
}

/* ---- Problems ------------------------------------------------------------ */

void UICodeEditor::setProblems(const LineProblems *problems)
{
    _problems = problems;
    invalidate();
}

/* Problem `p` of a line whose text is `text` as display columns (bytes past its end, columns). */
static UIProblemSpan spanOf(CoreStr text, const UICodeEditor::Problem &p, int tab)
{
    int           len = (int)text.len;
    UIProblemSpan s;
    s.begin = uiTextColumnOf(text, CORE_MIN(p.begin, len), tab) + CORE_MAX(p.begin - len, 0);
    s.end = uiTextColumnOf(text, CORE_MIN(p.end, len), tab) + CORE_MAX(p.end - len, 0);
    s.end = CORE_MAX(s.end, s.begin + 1);
    s.severity = p.severity;
    return s;
}

UIProblemSpan UICodeEditor::problemSpan(int line, int i) const
{
    return spanOf(buffer().line(line), _problems->problem(line, i), tabWidth());
}

void UICodeEditor::lineProblems(int line, CoreArray *out)
{
    int n = _problems ? _problems->problemCount(line) : 0;
    for (int i = 0; i < n; i++) {
        UIProblemSpan s = problemSpan(line, i);
        core_array_append(out, &s);
    }
}

bool UICodeEditor::problemsAt(UITextPos pos, UIString *out) const
{
    CoreStrBuf text;
    int        n = _problems && pos.line < lineCount() ? _problems->problemCount(pos.line) : 0;
    int        column = editor().column(pos);
    core_strbuf_init(&text);
    for (int i = 0; i < n; i++) {
        UIProblemSpan s = problemSpan(pos.line, i);
        if (column >= s.begin && column < s.end) {
            if (text.len > 0) {
                core_strbuf_append_char(&text, '\n');
            }
            core_strbuf_append_cstr(&text, _problems->problem(pos.line, i).text);
        }
    }
    out->set(text.data ? text.data : "", text.len);
    core_strbuf_fini(&text);
    return !out->empty();
}

void UICodeEditor::setGutterListener(GutterListener *listener)
{
    _gutterListener = listener;
    layout();
    invalidate();
}

void UICodeEditor::setTabWidth(int width)
{
    mutableEditor().setTabWidth(CORE_CLAMP(width, 1, (int)MAX_TAB_WIDTH));
    remeasure();
}

void UICodeEditor::setIndentWidth(int width)
{
    mutableEditor().setIndentWidth(CORE_CLAMP(width, 1, (int)MAX_TAB_WIDTH));
    invalidate();
}

void UICodeEditor::setShowIndentGuides(bool show)
{
    _indentGuides = show;
    invalidate();
}

void UICodeEditor::setRightMargin(int column)
{
    _rightMargin = CORE_MAX(column, 0);
    invalidate();
}

void UICodeEditor::setHighlightMatchedBrace(bool on)
{
    _matchBraces = on;
    _bracesStale = true;
    invalidate();
}

void UICodeEditor::setShowLineNumbers(bool show)
{
    _lineNumbers = show;
    layout();
    invalidate();
}

/* ---- Gutter and lines -------------------------------------------------- */

int UICodeEditor::digits() const
{
    int n = lineCount(), d = 1;
    for (; n >= 10; n /= 10) {
        d++;
    }
    return CORE_MAX(d, (int)MIN_DIGITS);
}

int UICodeEditor::gutterWidth() const
{
    const UILook *l = look();
    int notes = _lineNotes ? _lineNotes->noteChars() : 0;
    if (!l || (!_lineNumbers && !_gutterListener && notes == 0 && !showsFolds())) {
        return 0;
    }
    return l->gutterWidth(_lineNumbers ? digits() : 0, notes);
}

void UICodeEditor::paintGutter(UIPaintContext &ctx, const UIRect &row, int line)
{
    UIGutterRowView v;
    v.digits = _lineNumbers ? digits() : 0;
    v.number = v.digits > 0 ? line + 1 : 0;   /* 0 below the text: no number */
    v.current = line == cursor().line;
    v.marks = line >= 0 ? gutterMarks(line) : 0u;
    char note[32];
    v.noteChars = _lineNotes ? _lineNotes->noteChars() : 0;
    v.note = line >= 0 && v.noteChars > 0 && _lineNotes->lineNote(line, note, sizeof(note))
                 ? note
                 : NULL;
    v.fold = showsFolds() && line >= 0 ? foldMark(line) : UI_GUTTER_FOLD_NONE;
    ctx.look->paintGutterRow(ctx, row, v);
}

/* ---- Code folding (D-119) ---------------------------------------------------- */

void UICodeEditor::setFolder(const UITextFolder *folder)
{
    _folder = folder;
    _folds.setLanguage(_lexer, _folder, buffer());
    layout();
    rowsChanged();
}

void UICodeEditor::setShowFoldingOutline(bool show)
{
    _foldingOutline = show;
    layout();
    invalidate();
}

const UICodeFolds &UICodeEditor::folds()
{
    if (_folds.refresh(buffer())) {
        syncBars();
    }
    return _folds;
}

bool UICodeEditor::foldedAfter(int line) const
{
    return line + 1 < lineCount() && _folds.hidden(line + 1) && !_folds.hidden(line);
}

UIGutterFold UICodeEditor::foldMark(int line) const
{
    CoreStr text;
    bool    source;
    return foldedAfter(line)               ? UI_GUTTER_FOLD_FOLDED
         : _folds.at(line) >= 0            ? UI_GUTTER_FOLD_OPEN
         : !lineInsert(line, &text, &source) ? UI_GUTTER_FOLD_NONE
         : _inserts.has(line)              ? UI_GUTTER_FOLD_OPEN
                                           : UI_GUTTER_FOLD_FOLDED;
}

bool UICodeEditor::toggleFold(int line)
{
    int i = folds().at(line);
    if (i < 0) {
        return toggleInsert(line, !_inserts.has(line));
    }
    ViewTop top = viewTop();
    _folds.setCollapsed(i, !foldedAfter(line));
    foldsChanged(top);
    return true;
}

/* ---- Inline expansions (D-121) ----------------------------------------------- */

bool UICodeEditor::lineInsert(int line, CoreStr *text, bool *source) const
{
    return _lineInserts != NULL && line >= 0 && line < lineCount() &&
           _lineInserts->lineInsert(line, buffer().line(line), text, source);
}

bool UICodeEditor::toggleInsert(int line, bool open)
{
    CoreStr text;
    bool    source;
    ViewTop top = viewTop();
    if (!lineInsert(line, &text, &source)) {
        return false;
    }
    if (open) {
        _inserts.add(line, text, source ? _lexer : NULL);
    } else {
        _inserts.remove(line);
    }
    rowsChanged();
    keepView(top);
    return true;
}

void UICodeEditor::setInserts(const LineInserts *inserts)
{
    bool column = (_lineInserts != NULL) != (inserts != NULL);   /* the markers' column */
    _lineInserts = inserts;
    for (int i = _inserts.count() - 1; i >= 0; i--) {   /* those open, as they are now */
        int     line = _inserts.lineAt(i);
        CoreStr text;
        bool    source;
        if (!lineInsert(line, &text, &source)) {
            _inserts.remove(line);
        } else if (!_inserts.shows(line, text)) {
            _inserts.add(line, text, source ? _lexer : NULL);
        }
    }
    if (column) {
        layout();
    }
    rowsChanged();
}

void UICodeEditor::insertedProblems(int row, CoreStr text, CoreArray *out)
{
    int line, index, n;
    if (!_lineInserts || !_inserts.insertedAt(row, &line, &index)) {
        return;
    }
    n = _lineInserts->insertProblemCount(line, index);
    for (int i = 0; i < n; i++) {
        UIProblemSpan s = spanOf(text, _lineInserts->insertProblem(line, index, i), tabWidth());
        core_array_append(out, &s);
    }
}

bool UICodeEditor::insertedProblemsAt(int row, int column, UIString *out) const
{
    CoreStrBuf text;
    CoreStr    line;
    int        owner, index, n;
    if (!_lineInserts || !_inserts.insertedAt(row, &owner, &index) ||
        !_inserts.insertedText(row, &line)) {
        return false;
    }
    n = _lineInserts->insertProblemCount(owner, index);
    core_strbuf_init(&text);
    for (int i = 0; i < n; i++) {
        Problem       p = _lineInserts->insertProblem(owner, index, i);
        UIProblemSpan s = spanOf(line, p, tabWidth());
        if (column >= s.begin && column < s.end) {
            if (text.len > 0) {
                core_strbuf_append_char(&text, '\n');
            }
            core_strbuf_append_cstr(&text, p.text);
        }
    }
    out->set(text.data ? text.data : "", text.len);
    core_strbuf_fini(&text);
    return !out->empty();
}

bool UICodeEditor::showInserted(int line, int index)
{
    UITextPos at = uiTextPos(line, 0);
    int       row;
    if (!_inserts.has(line) && !toggleInsert(line, true)) {
        return false;
    }
    select(at, at);
    row = _inserts.rowOfInserted(line, index);
    centerCursor(row >= 0 ? row - rowOf(line) : 0);
    _markLine = line, _markIndex = index, _markCursor = at;
    invalidate();
    return true;
}

void UICodeEditor::insertedStyle(int row, UITextLineView &v) const
{
    int line, index;
    UITextArea::insertedStyle(row, v);
    if (!(cursor() == _markCursor) || hasSelection()) {
        _markLine = -1;   /* the cursor moved: no more */
    }
    if (_markLine >= 0 && _inserts.insertedAt(row, &line, &index) && line == _markLine &&
        index == _markIndex) {
        v.bg = UI_ROLE_EDITOR_SELECTED_BG;   /* where a jump went */
    }
}

int UICodeEditor::insertedColumns() const
{
    return _inserts.widest(tabWidth());
}

void UICodeEditor::insertedColors(int row, CoreStr text, int columns, CoreArray *out)
{
    int state;
    if (!_lexer || !_inserts.insertedLine(row, &text, &state) || state < 0) {
        return;
    }
    core_array_clear(&_tokens);
    _lexer->lexLine(text, state, &_tokens);
    tokenKinds(text, &_kinds);
    columnRoles(text, CORE_ARRAY_DATA(&_kinds, uint8_t), false, columns, out);
}

/* Lines folded where a cursor goes are shown. */
void UICodeEditor::showCursors()
{
    const UITextEditor &e = editor();
    bool                shown = false;
    folds();
    for (int i = 0; i < e.selectionCount(); i++) {
        shown = _folds.show(e.selection(i).cursor.line) || shown;
    }
    if (shown) {
        rowsChanged();
    }
}

void UICodeEditor::foldsChanged(const ViewTop &top)
{
    UITextPos at = cursor();
    bool      moved = _folds.hidden(at.line);
    if (moved) {
        int line = lineOf(rowOf(at.line));
        at = uiTextPos(line, buffer().lineLength(line));
        select(at, at);
    }
    rowsChanged();
    keepView(top);
    if (moved) {
        scrollToCursor();   /* only as far as it needs */
    }
}

void UICodeEditor::expandRegion()
{
    int     i = folds().at(cursor().line);
    ViewTop top = viewTop();
    if (i >= 0 && foldedAfter(cursor().line)) {
        _folds.setCollapsed(i, false);
        foldsChanged(top);
    } else if (i < 0 && !_inserts.has(cursor().line)) {
        toggleInsert(cursor().line, true);
    }
}

void UICodeEditor::collapseRegion()
{
    int     i = folds().around(cursor().line);
    ViewTop top = viewTop();
    if (_inserts.has(cursor().line)) {
        toggleInsert(cursor().line, false);
    } else if (i >= 0) {
        _folds.setCollapsed(_folds.at(_folds.region(i).first), true);
        foldsChanged(top);
    }
}

void UICodeEditor::expandAllRegions()
{
    ViewTop top = viewTop();
    folds();
    _folds.setAll(false);
    foldsChanged(top);
}

void UICodeEditor::collapseAllRegions()
{
    ViewTop top = viewTop();
    folds();
    _folds.setAll(true);
    foldsChanged(top);
}

/* The current line has its own background while nothing is selected. */
void UICodeEditor::lineStyle(int line, UITextLineView &v, bool *showSelection) const
{
    bool current = line == cursor().line && !hasSelection();
    size_t i;
    v.fg = UI_ROLE_EDITOR_FG;
    v.bg = current ? UI_ROLE_EDITOR_CURRENT_LINE : UI_ROLE_EDITOR_BG;
    v.selFg = UI_ROLE_EDITOR_SELECTED_FG;
    v.selBg = UI_ROLE_EDITOR_SELECTED_BG;
    *showSelection = true;
    for (i = 0; i < _highlights.count; i++) {
        const LineHighlight *h = CORE_ARRAY_AT(&_highlights, LineHighlight, i);
        if (h->line == line) {
            v.fg = h->fg;
            v.bg = h->bg;
        }
    }
}

/* ---- Syntax colors ------------------------------------------------------ */

void UICodeEditor::setLexer(const UITextLexer *lexer)
{
    _lexer = lexer;
    _states.reset(buffer());
    _folds.setLanguage(_lexer, _folder, buffer());
    _inserts.clear();   /* lexed by the one before */
    rowsChanged();
}

void UICodeEditor::setNames(const UITextNames *names)
{
    _names = names;
    invalidate();
}

/* The kinds a name's meaning may change. */
static bool isName(UITokenKind kind)
{
    return kind == UI_TOKEN_NAME || kind == UI_TOKEN_FUNCTION || kind == UI_TOKEN_TYPE ||
           kind == UI_TOKEN_CONSTANT;
}

void UICodeEditor::onTextChanged(const UITextChange &change)
{
    UITextArea::onTextChanged(change);
    _states.update(change);
    _folds.update(change);
    _inserts.update(change);
    _markLine = -1;
    _changed.update(change);
    _bracesStale = true;
    core_array_clear(&_extendCounts);   /* Shrink selection's steps are of the old text */
    core_array_clear(&_extendSteps);
}

void UICodeEditor::lineTokens(int line, CoreArray *tokens)
{
    if (_lexer) {
        _lexer->lexLine(buffer().line(line), _states.stateAt(buffer(), *_lexer, line), tokens);
    }
}

void UICodeEditor::lineKinds(int line, CoreStr text, bool names, CoreArray *out)
{
    uint8_t *kind;
    size_t   k;

    core_array_clear(&_tokens);
    if (_lexer && text.len > 0) {
        _lexer->lexLine(text, _states.stateAt(buffer(), *_lexer, line), &_tokens);
    }
    tokenKinds(text, out);
    kind = CORE_ARRAY_DATA(out, uint8_t);
    for (k = 0; names && _names && k < _tokens.count; k++) {
        const UIToken *t = CORE_ARRAY_AT(&_tokens, UIToken, k);
        if (isName(t->kind)) {
            memset(kind + t->start,
                   _names->nameKind(line, core_str_make(text.ptr + t->start, (size_t)t->length),
                                    t->kind),
                   (size_t)t->length);
        }
    }
}

/* The kind of every byte of `text` from _tokens. */
void UICodeEditor::tokenKinds(CoreStr text, CoreArray *out) const
{
    uint8_t *kind;
    core_array_resize(out, text.len);
    kind = CORE_ARRAY_DATA(out, uint8_t);
    if (text.len > 0) {
        memset(kind, UI_TOKEN_TEXT, text.len);
    }
    for (size_t k = 0; k < _tokens.count; k++) {
        const UIToken *t = CORE_ARRAY_AT(&_tokens, UIToken, k);
        memset(kind + t->start, t->kind, (size_t)t->length);
    }
}

/* A role per display column from the bytes' kinds (a tab takes its columns in its kind), the
 * plain color after the text; all dim when `inactive`. */
void UICodeEditor::columnRoles(CoreStr text, const uint8_t *kind, bool inactive, int columns,
                               CoreArray *out) const
{
    size_t i = 0;
    int    tab = tabWidth(), column = 0;
    while (i < text.len && column < columns) {
        uint32_t cp;
        UIRole   role = inactive ? UI_ROLE_SYNTAX_INACTIVE
                                 : UITokenStyle::role((UITokenKind)kind[i]);
        int      width;
        i += core_utf8_decode(text.ptr + i, text.len - i, &cp);
        width = cp == '\t' && tab > 0 ? tab - column % tab : 1;
        for (; width > 0; width--, column++) {
            core_array_append(out, &role);
        }
    }
    while (column++ < columns) {
        UIRole plain = UI_ROLE_EDITOR_FG;
        core_array_append(out, &plain);
    }
}

/* The kind of every byte from the tokens, then a role per display column
 * (a tab takes its columns in its kind); an inactive line all dim. */
void UICodeEditor::lineColors(int line, int columns, CoreArray *out)
{
    CoreStr text;
    size_t  k;
    bool    inactive;

    if (!_lexer) {
        return;
    }
    for (k = 0; k < _highlights.count; k++) {
        if (CORE_ARRAY_AT(&_highlights, LineHighlight, k)->line == line) {
            return;   /* a highlighted line is all in its color */
        }
    }
    text = buffer().line(line);
    inactive = _names != NULL && _names->inactiveLine(line);
    lineKinds(line, text, !inactive, &_kinds);
    columnRoles(text, CORE_ARRAY_DATA(&_kinds, uint8_t), inactive, columns, out);
}

/* ---- Guides and matched braces -------------------------------------------- */

int UICodeEditor::indentColumns(int line) const
{
    CoreStr text = buffer().line(line);
    size_t  n = 0;
    while (n < text.len && (text.ptr[n] == ' ' || text.ptr[n] == '\t')) {
        n++;
    }
    return n == text.len ? -1 : uiTextColumnOf(text, (int)n, tabWidth());
}

/* Indent guides at each level of the indentation (a blank line's: the
 * shallower of the lines around it), the matched braces, the margin. */
void UICodeEditor::lineGuides(int line, CoreArray *guides, CoreArray *braces, int *margin)
{
    int i, width, unit = indentWidth();

    *margin = _rightMargin > 0 ? _rightMargin : -1;
    if (line < 0) {
        return;
    }
    for (i = 0; i < _braceCount; i++) {
        if (_braceAt[i].line == line) {
            int column = editor().column(_braceAt[i]);
            core_array_append(braces, &column);
        }
    }
    if (!_indentGuides) {
        return;
    }
    width = indentColumns(line);
    if (width < 0) {
        int up = -1, down = -1, k;
        for (k = 1; k <= GUIDE_SEARCH_LINES && up < 0 && line - k >= 0; k++) {
            up = indentColumns(line - k);
        }
        for (k = 1; k <= GUIDE_SEARCH_LINES && down < 0 && line + k < lineCount(); k++) {
            down = indentColumns(line + k);
        }
        width = CORE_MIN(CORE_MAX(up, 0), CORE_MAX(down, 0));
    }
    for (i = 0; i < width; i += unit) {
        core_array_append(guides, &i);
    }
}

void UICodeEditor::codeKinds(int line, CoreArray *out)
{
    lineKinds(line, buffer().line(line), false, out);
}

/* The bracket at the cursor, else the one just before it (IntelliJ's). */
void UICodeEditor::updateBraces()
{
    static const char *const PAIRS[] = { "()", "[]", "{}" };
    UITextPos at = cursor();
    int       k;

    if (!_bracesStale && at == _braceCursor) {
        return;
    }
    _bracesStale = false;
    _braceCursor = at;
    _braceCount = 0;
    UICodeScan scan(*this);
    for (k = 0; _matchBraces && _braceCount == 0 && k < 2; k++) {
        UITextPos pos = uiTextPos(at.line, at.column - k);
        CoreStr   text = buffer().line(at.line);
        size_t    p;
        if (pos.column < 0 || pos.column >= (int)text.len || !scan.isCode(pos)) {
            continue;
        }
        for (p = 0; p < CORE_ARRAY_COUNT(PAIRS) && _braceCount == 0; p++) {
            int side = text.ptr[pos.column] == PAIRS[p][0]   ? 1
                       : text.ptr[pos.column] == PAIRS[p][1] ? -1
                                                             : 0;
            if (side != 0 && scan.findMatch(pos, PAIRS[p], side, &_braceAt[1])) {
                _braceAt[0] = pos;
                _braceCount = 2;
            }
        }
    }
}

bool UICodeEditor::matchedBraces(UITextPos *at, UITextPos *match)
{
    updateBraces();
    if (_braceCount < 2) {
        return false;
    }
    *at = _braceAt[0];
    *match = _braceAt[1];
    return true;
}

void UICodeEditor::paint(UIPaintContext &ctx)
{
    folds();
    updateBraces();
    UITextArea::paint(ctx);
}

/* ---- Search -------------------------------------------------------------- */

void UICodeEditor::setSearch(UITextSearch *search)
{
    _search = search;
    invalidate();
}

/* The matches as display columns. */
void UICodeEditor::lineMarks(int line, CoreArray *out)
{
    CoreStr text;
    size_t  first = out->count, i;
    int    *cols;

    if (!_search || !_search->active()) {
        return;
    }
    text = buffer().line(line);
    _search->matchesInLine(text, out);
    cols = CORE_ARRAY_DATA(out, int);
    for (i = first; i < out->count; i++) {
        cols[i] = editor().column(uiTextPos(line, cols[i]));
    }
}

int UICodeEditor::replaceAll(UITextSearch &search, const char *with, size_t withLength)
{
    CoreArray  ranges, offsets, cols;
    CoreStrBuf texts;
    int        line, k, n = 0;
    size_t     zero = 0;

    core_array_init(&ranges, sizeof(UITextSelection));
    core_array_init(&offsets, sizeof(size_t));
    core_array_init(&cols, sizeof(int));
    core_strbuf_init(&texts);
    core_array_append(&offsets, &zero);
    for (line = 0; line < lineCount(); line++) {
        CoreStr text = buffer().line(line);
        core_array_clear(&cols);
        search.matchesInLine(text, &cols);
        for (k = 0; k < (int)cols.count / 2; k++) {
            UITextSelection *r = (UITextSelection *)core_array_push(&ranges);
            int a = *CORE_ARRAY_AT(&cols, int, (size_t)(2 * k));
            int b = *CORE_ARRAY_AT(&cols, int, (size_t)(2 * k + 1));
            r->anchor = uiTextPos(line, a);
            r->cursor = uiTextPos(line, b);
            search.replacement(text, a, b, with, withLength, &texts);
            core_array_append(&offsets, &texts.len);
            n++;
        }
    }
    mutableEditor().replaceEach(CORE_ARRAY_DATA(&ranges, UITextSelection), n,
                                texts.data ? texts.data : "",
                                CORE_ARRAY_DATA(&offsets, size_t));
    updated();
    core_array_fini(&ranges);
    core_array_fini(&offsets);
    core_array_fini(&cols);
    core_strbuf_fini(&texts);
    return n;
}

/* ---- Save actions ----------------------------------------------------------- */

/* Whether a cursor is on `line`. */
static bool hasCursor(const UITextEditor &e, int line)
{
    int i;
    for (i = 0; i < e.selectionCount(); i++) {
        if (e.selection(i).cursor.line == line) {
            return true;
        }
    }
    return false;
}

int UICodeEditor::cleanUpForSave(StripSpaces strip, bool finalNewline)
{
    CoreArray  ranges, offsets, kept;
    CoreStrBuf texts;
    int        line, last = lineCount() - 1, i, n;
    size_t     zero = 0;

    core_array_init(&ranges, sizeof(UITextSelection));
    core_array_init(&offsets, sizeof(size_t));
    core_array_init(&kept, sizeof(UITextSelection));
    core_strbuf_init(&texts);
    core_array_append(&offsets, &zero);
    for (line = 0; line <= last; line++) {
        CoreStr text = buffer().line(line);
        size_t  end = text.len;
        bool    stripped = strip == STRIP_ALL || (strip == STRIP_CHANGED && lineChanged(line));
        if (stripped && !hasCursor(editor(), line)) {
            while (end > 0 && (text.ptr[end - 1] == ' ' || text.ptr[end - 1] == '\t')) {
                end--;
            }
        }
        if (line == last && finalNewline && end > 0) {
            core_strbuf_append_char(&texts, '\n');   /* the break after the last line */
        } else if (end == text.len) {
            continue;
        }
        UITextSelection *r = (UITextSelection *)core_array_push(&ranges);
        r->anchor = uiTextPos(line, (int)end);
        r->cursor = uiTextPos(line, (int)text.len);
        core_array_append(&offsets, &texts.len);
    }
    n = (int)ranges.count;
    if (n > 0) {
        const UITextEditor &e = editor();
        for (i = 0; i < e.selectionCount(); i++) {   /* the primary last */
            const UITextSelection &s = e.selection((e.primaryIndex() + 1 + i) %
                                                   e.selectionCount());
            core_array_append(&kept, &s);
        }
        mutableEditor().replaceEach(CORE_ARRAY_DATA(&ranges, UITextSelection), n,
                                    texts.data ? texts.data : "",
                                    CORE_ARRAY_DATA(&offsets, size_t));
        for (i = 0; i < (int)kept.count; i++) {
            const UITextSelection *s = CORE_ARRAY_AT(&kept, UITextSelection, (size_t)i);
            if (i == 0) {
                mutableEditor().select(s->anchor, s->cursor);
            } else {
                mutableEditor().addSelection(s->anchor, s->cursor);
            }
        }
        updated();
    }
    core_array_fini(&ranges);
    core_array_fini(&offsets);
    core_array_fini(&kept);
    core_strbuf_fini(&texts);
    return n;
}

void UICodeEditor::goTo(int line, int column)
{
    UITextPos at;
    line = CORE_CLAMP(line, 0, lineCount() - 1);
    at = editor().atColumn(line, CORE_MAX(column, 0));
    select(at, at);
    centerCursor();   /* a jump: the line in the middle */
}

/* ---- Assistance (D-047) ------------------------------------------------- */

void UICodeEditor::setAssist(UICodeAssist *assist)
{
    if (_completion) {
        _completion->close();
    }
    closeParameterInfo();
    _assist = assist;
}

void UICodeEditor::complete()
{
    if (_completion) {
        _completion->close();
    }
    if (_assist) {
        _completion = UICompletionPopup::open(this, _assist, false);
    }
}

void UICodeEditor::completionClosed(UICompletionPopup *popup)
{
    if (_completion == popup) {
        _completion = NULL;
    }
}

void UICodeEditor::insertCompletion(UITextPos start, bool wholeWord, const char *text, int caret)
{
    CoreStr   line = buffer().line(start.line);
    int       end = cursor().line == start.line ? cursor().column : start.column;
    UITextPos at;

    while (wholeWord && end < (int)line.len && UINameMatch::isNameByte(line.ptr[end])) {
        end++;
    }
    select(start, uiTextPos(start.line, end));
    replaceSelection(text, strlen(text));
    at = uiTextPos(start.line, start.column + caret);
    select(at, at);
    updateParameterInfo(true);   /* inside the parentheses of a function */
}

/* A name starts (a name byte after none, not a digit), or a member
 * follows: '.', "->", "::". */
bool UICodeEditor::startsCompletion(uint32_t codepoint) const
{
    CoreStr line = buffer().line(cursor().line);
    int     at = cursor().column - 1;   /* the byte typed */
    char    before = at > 0 ? line.ptr[at - 1] : ' ';

    if (codepoint == '.' || (codepoint == '>' && before == '-') ||
        (codepoint == ':' && before == ':')) {
        return true;
    }
    return codepoint < 0x80 && UINameMatch::isNameByte((char)codepoint) &&
           !(codepoint >= '0' && codepoint <= '9') && !UINameMatch::isNameByte(before);
}

/* The name at byte `column` of `line`: its bytes [*begin, *end); false: none. */
static bool nameIn(CoreStr line, int column, int *begin, int *end)
{
    int a = column, b = column;
    if (column < 0 || column >= (int)line.len || !UINameMatch::isNameByte(line.ptr[column])) {
        return false;
    }
    while (a > 0 && UINameMatch::isNameByte(line.ptr[a - 1])) {
        a--;
    }
    while (b < (int)line.len && UINameMatch::isNameByte(line.ptr[b])) {
        b++;
    }
    *begin = a;
    *end = b;
    return true;
}

bool UICodeEditor::nameAt(UITextPos pos, int *begin, int *end) const
{
    return nameIn(buffer().line(pos.line), pos.column, begin, end);
}

void UICodeEditor::colorCode(UITooltipContent *content) const
{
    CoreArray roles;
    if (!_lexer || content->code.empty()) {
        return;
    }
    core_array_init(&roles, sizeof(UIRole));
    UITokenStyle::lineRoles(*_lexer, core_str_make(content->code.cStr(), content->code.length()),
                            0, &roles);
    content->setRoles(CORE_ARRAY_DATA(&roles, UIRole), roles.count);
    core_array_fini(&roles);
}

/* The problems' messages first (as IntelliJ's), a blank line, then what documents the name. */
/* A tooltip's text: the problems (when `problem`) above the name's documentation (when
 * `named`, else none). */
static void withProblems(bool named, bool problem, const UIString &problems,
                         UITooltipContent *out)
{
    if (!named) {
        out->clear();
    }
    if (problem) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_cstr(&text, problems.cStr());
        if (!out->text.empty()) {
            core_strbuf_append_cstr(&text, "\n\n");
            core_strbuf_append_cstr(&text, out->text.cStr());
        }
        out->text.set(text.data, text.len);
        core_strbuf_fini(&text);
    }
}

bool UICodeEditor::tipAt(UITextPos pos, UITooltipContent *out, int *begin, int *end) const
{
    UIString problems;
    bool     named = nameAt(pos, begin, end);
    bool     problem = problemsAt(pos, &problems);
    named = named && _assist && _assist->describe(uiTextPos(pos.line, *begin), out);
    if (named) {
        _lastTip = uiTextPos(pos.line, *begin);
    }
    withProblems(named, problem, problems, out);
    if (problem && !named) {
        *begin = *end = pos.column;
    }
    colorCode(out);
    return named || problem;
}

bool UICodeEditor::insertedTipAt(int row, int column, UITooltipContent *out, int *begin,
                                 int *end) const
{
    UIString  problems;
    CoreStr   text;
    CoreArray tokens;
    int       line, index, state, a, b;
    if (!_inserts.insertedAt(row, &line, &index) || !_inserts.insertedLine(row, &text, &state)) {
        return false;
    }
    int  byte = uiTextByteOf(text, column, tabWidth());
    bool named = _assist && _lexer && state >= 0 && nameIn(text, byte, &a, &b);
    bool problem = insertedProblemsAt(row, column, &problems);
    if (named) {
        core_array_init(&tokens, sizeof(UIToken));
        _lexer->lexLine(text, state, &tokens);
        named = _assist->describeInserted(line, text, CORE_ARRAY_DATA(&tokens, UIToken),
                                          (int)tokens.count, a, out);
        core_array_fini(&tokens);
    }
    withProblems(named, problem, problems, out);
    *begin = named ? uiTextColumnOf(text, a, tabWidth()) : column;
    *end = named ? uiTextColumnOf(text, b, tabWidth()) : column + 1;
    colorCode(out);
    return named || problem;
}

void UICodeEditor::showDocumentation()
{
    UITooltipContent content;
    int              a, b;
    if (tipAt(cursor(), &content, &a, &b)) {
        showTip(content);
    }
}

void UICodeEditor::showTip(const UITooltipContent &content)
{
    UIScreen *s = screen();
    UIRect    at = cellRect(cursor());
    int       a, b;

    if (!s) {
        return;
    }
    if (nameAt(cursor(), &a, &b)) {
        UIRect first = cellRect(uiTextPos(cursor().line, a));
        at = UIRect(first.x, first.y, cellRect(uiTextPos(cursor().line, b)).x - first.x, at.h);
    }
    at = at.translated(screenOrigin().x, screenOrigin().y);
    s->tooltips().showContent(this, at, UIPoint(at.x, at.y), content);
}

/* What the pointer at `pos` points at for the debugger (IntelliJ's): the selection when it is
 * on it (one line), else the name there with the members before it ("ship->pos.x"); its
 * columns [*begin, *end). */
bool UICodeEditor::expressionAt(UITextPos pos, UIString *out, int *begin, int *end) const
{
    UITextPos s = selectionBegin(), e = selectionEnd();
    CoreStr   line = buffer().line(pos.line);
    if (hasSelection() && s.line == e.line && s.line == pos.line && pos.column >= s.column &&
        pos.column < e.column) {
        *begin = s.column;
        *end = e.column;
    } else if (!nameAt(pos, begin, end) || !valueTokenAt(pos)) {
        return false;
    } else {   /* back over "." and "->" and the names before them */
        int a = *begin;
        for (;;) {
            int dot = a >= 1 && line.ptr[a - 1] == '.' ? a - 1
                      : a >= 2 && line.ptr[a - 1] == '>' && line.ptr[a - 2] == '-' ? a - 2
                                                                                  : -1;
            if (dot <= 0 || !UINameMatch::isNameByte(line.ptr[dot - 1])) {
                break;
            }
            for (a = dot; a > 0 && UINameMatch::isNameByte(line.ptr[a - 1]); a--) {
            }
        }
        *begin = a;
    }
    out->set(line.ptr + *begin, (size_t)(*end - *begin));
    return true;
}

bool UICodeEditor::cursorExpression(UIString *out) const
{
    UITextPos at = cursor(), s = selectionBegin(), e = selectionEnd();
    int       a, b;
    if (hasSelection() && s.line == e.line) {
        CoreStr line = buffer().line(s.line);
        out->set(line.ptr + s.column, (size_t)(e.column - s.column));
        return true;
    }
    return expressionAt(at, out, &a, &b) ||
           (at.column > 0 && expressionAt(uiTextPos(at.line, at.column - 1), out, &a, &b));
}

void UICodeEditor::addContextCommands(const char *const *ids, int count, ContextPlace place,
                                      bool whenEnabled)
{
    ContextGroup g;
    g.ids = ids;
    g.count = count;
    g.place = place;
    g.whenEnabled = whenEnabled;
    core_array_append(&_contextGroups, &g);
}

/* The groups of `place` into `menu`, a separator before each that adds something (none before
 * the first when `first`). */
void UICodeEditor::addContextGroups(UIMenu *menu, ContextPlace place, bool first) const
{
    const UIScreen       *s = screen();
    const UICommandTable *table = s != NULL ? s->commands() : NULL;
    for (size_t g = 0; g < _contextGroups.count; g++) {
        const ContextGroup *group = CORE_ARRAY_AT(&_contextGroups, ContextGroup, g);
        bool                separated = first;
        if (group->place != place) {
            continue;
        }
        for (int i = 0; i < group->count; i++) {
            if (group->whenEnabled && (table == NULL || !table->enabled(group->ids[i]))) {
                continue;
            }
            if (!separated) {
                menu->addSeparator();
                separated = true;
            }
            menu->addCommand(group->ids[i]);
        }
        first = first && !separated;
    }
}

bool UICodeEditor::onContextMenu(int x, int y, bool keyboard)
{
    UIMenu *menu = new UIMenu("");
    if (!keyboard && x < textRect().x) {   /* the gutter's menu, on its line */
        UITextPos at = positionAt(textRect().x, y);
        if (cursor().line != at.line) {
            goTo(at.line, 0);
        }
        addContextGroups(menu, CONTEXT_GUTTER, true);
        return UIPopupMenu::show(this, menu, UIPoint(x, y));
    }
    if (!keyboard && textRect().contains(x, y)) {   /* outside the selection: the cursor there */
        UITextPos at = positionAt(x, y), s = selectionBegin(), e = selectionEnd();
        bool      inside = hasSelection() && (at.line > s.line || (at.line == s.line &&
                                                                   at.column >= s.column)) &&
                      (at.line < e.line || (at.line == e.line && at.column < e.column));
        if (!inside) {
            goTo(at.line, at.column);
        }
    }
    addEditCommands(menu);
    addContextGroups(menu, CONTEXT_TEXT, false);
    return UIPopupMenu::show(this, menu, UIPoint(x, y));
}

/* While debugging, the value of what the pointer is on (IntelliJ's), to inspect, above the
 * problems and the documentation there. */
UIWidget *UICodeEditor::tooltipPopupAt(int x, int y, UITooltipContent *below, UIRect *area) const
{
    UITextPos pos;
    UIRect    cell;
    UIString  expression;
    UIWidget *value;
    int       a, b, c, d;
    if (!_assist || !textRect().contains(x, y)) {
        return NULL;
    }
    pos = positionAt(x, y);
    cell = cellRect(pos);
    if (y < cell.y || y >= cell.bottom()) {
        return NULL;   /* an inserted row: not the line's */
    }
    if (x < cell.x || x >= cell.right() || !expressionAt(pos, &expression, &a, &b) ||
        (value = _assist->valueView(expression.cStr())) == NULL) {
        return NULL;
    }
    if (!tipAt(pos, below, &c, &d)) {
        below->clear();
    }
    UIRect first = cellRect(uiTextPos(pos.line, a));
    *area = UIRect(first.x, first.y, cellRect(uiTextPos(pos.line, b)).x - first.x, first.h);
    return value;
}

bool UICodeEditor::valueTokenAt(UITextPos pos) const
{
    static const UITokenKind NOT_VALUES[] = { UI_TOKEN_KEYWORD, UI_TOKEN_TYPE, UI_TOKEN_COMMENT,
                                              UI_TOKEN_STRING, UI_TOKEN_NUMBER,
                                              UI_TOKEN_PREPROCESSOR, UI_TOKEN_DIRECTIVE,
                                              UI_TOKEN_OPERATOR, UI_TOKEN_ESCAPE };
    CoreArray   tokens;
    UITokenKind kind = UI_TOKEN_TEXT;
    if (!_lexer) {
        return true;
    }
    core_array_init(&tokens, sizeof(UIToken));
    _lexer->lexLine(buffer().line(pos.line), _states.stateAt(buffer(), *_lexer, pos.line),
                    &tokens);
    for (size_t k = 0; k < tokens.count; k++) {
        const UIToken *t = CORE_ARRAY_AT(&tokens, UIToken, k);
        if (pos.column >= t->start && pos.column < t->start + t->length) {
            kind = t->kind;
        }
    }
    core_array_fini(&tokens);
    for (size_t i = 0; i < CORE_ARRAY_COUNT(NOT_VALUES); i++) {
        if (kind == NOT_VALUES[i]) {
            return false;
        }
    }
    return true;
}

/* Over the gutter's notes' column (its right end), what the line's note means. */
bool UICodeEditor::noteTipAt(int x, int y, UITooltipContent *out, UIRect *area) const
{
    const UILook *l = look();
    UIRect        text = textRect();
    int           notes = _lineNotes ? _lineNotes->noteChars() : 0;
    int           digits = _lineNumbers ? this->digits() : 0;
    char          note[32];
    if (l == NULL || notes == 0 || x >= text.x || y >= text.bottom()) {
        return false;
    }
    int       column = l->gutterWidth(digits, notes) - l->gutterWidth(digits, 0);
    int       end = text.x - (l->gutterFoldWidth() - charWidth());   /* before the gap */
    UITextPos at = positionAt(text.x, y);
    UIRect    row = cellRect(at);
    if (x < end - column || x >= end || y < row.y || y >= row.bottom() ||
        !_lineNotes->lineNote(at.line, note, sizeof(note)) ||
        !_lineNotes->noteTip(at.line, &out->text)) {
        return false;
    }
    *area = UIRect(end - column, row.y, column, row.h);
    return true;
}

/* The problems and the documentation of the name under the pointer. */
bool UICodeEditor::tooltipContentAt(int x, int y, UITooltipContent *out, UIRect *area) const
{
    UITextPos pos;
    UIRect    first, cell;
    int       a, b;

    if (noteTipAt(x, y, out, area)) {
        return true;
    }
    if ((!_assist && !_problems && !_lineInserts) || !textRect().contains(x, y)) {
        return UITextArea::tooltipContentAt(x, y, out, area);
    }
    int     row = rowAt(y), column = columnAt(x);
    CoreStr inserted;
    if (row >= 0 && row < rowCount() && _inserts.insertedText(row, &inserted)) {
        /* an inserted row: its problems and names there, nothing of the line before */
        UIRect start = cellRect(uiTextPos(lineOf(row), 0));   /* the row before's column 0 */
        int    owner = rowOf(lineOf(row));
        if (!insertedTipAt(row, column, out, &a, &b)) {
            return false;
        }
        *area = UIRect(start.x + a * start.w, start.y + (row - owner) * start.h,
                       (b - a) * start.w, start.h);
        return true;
    }
    pos = positionAt(x, y);
    cell = cellRect(pos);
    if (x < cell.x || x >= cell.right() || !tipAt(pos, out, &a, &b)) {
        return false;
    }
    first = cellRect(uiTextPos(pos.line, a));
    *area = a < b ? UIRect(first.x, first.y, cellRect(uiTextPos(pos.line, b)).x - first.x,
                           first.h)
                  : cell;
    return true;
}

/* ---- Parameter info ------------------------------------------------------ */

void UICodeEditor::updateParameterInfo(bool open)
{
    UIScreen        *s = screen();
    UITooltipContent content;
    UIRect           cell;
    UISize           size, shadow;
    int              column, x, y;

    if (!_hint && !open) {
        return;
    }
    if (!_assist || !s || !s->root() || !look() || hasSelection() ||
        !_assist->signature(cursor(), &content, &column)) {
        closeParameterInfo();
        return;
    }
    colorCode(&content);
    if (_hint) {
        _hint->setContent(content);
    } else {
        _hint = new UICodeEditorHint(this, content);
        s->root()->addChild(_hint);
    }
    /* Above the line, from the '(' (below when there is no room). */
    cell = cellRect(uiTextPos(cursor().line, column));
    cell = cell.translated(screenOrigin().x, screenOrigin().y);
    size = _hint->boxSize();
    shadow = look()->shadowSize();
    x = CORE_MAX(CORE_MIN(cell.x, s->root()->rect().w - size.w - shadow.w), 0);
    y = cell.y - size.h - shadow.h;
    _hint->placeBox(x, y >= 0 ? y : cell.bottom());
}

void UICodeEditor::closeParameterInfo()
{
    UICodeEditorHint *hint = static_cast<UICodeEditorHint *>(_hint);
    if (hint) {
        _hint = NULL;
        hint->detach();
        if (hint->parent()) {
            hint->parent()->removeChild(hint);
        }
        delete hint;
    }
}

void UICodeEditor::hintGone(UITooltipWidget *hint)
{
    if (_hint == hint) {
        _hint = NULL;
    }
}

/* The code editor's own standard commands: what each does, and when it can. */
struct UICodeEditor::CodeCommand {
    const char *id;
    void (UICodeEditor::*run)();
    bool (UICodeEditor::*enabled)() const;
};

const UICodeEditor::CodeCommand UICodeEditor::CODE_COMMANDS[] = {
    { UI_COMMAND_COMPLETE, &UICodeEditor::complete, &UICodeEditor::canComplete },
    { UI_COMMAND_DOCUMENTATION, &UICodeEditor::showDocumentation, &UICodeEditor::hasAssist },
    { UI_COMMAND_PARAMETER_INFO, &UICodeEditor::openParameterInfo, &UICodeEditor::hasAssist },
    { UI_COMMAND_EXTEND_SELECTION, &UICodeEditor::extendSelection, &UICodeEditor::always },
    { UI_COMMAND_SHRINK_SELECTION, &UICodeEditor::shrinkSelection, &UICodeEditor::canShrink },
    { UI_COMMAND_EXPAND_REGION, &UICodeEditor::expandRegion, &UICodeEditor::canFold },
    { UI_COMMAND_COLLAPSE_REGION, &UICodeEditor::collapseRegion, &UICodeEditor::canFold },
    { UI_COMMAND_EXPAND_ALL_REGIONS, &UICodeEditor::expandAllRegions, &UICodeEditor::canFold },
    { UI_COMMAND_COLLAPSE_ALL_REGIONS, &UICodeEditor::collapseAllRegions,
      &UICodeEditor::canFold },
};

const UICodeEditor::CodeCommand *UICodeEditor::codeCommand(UICommandId id)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(CODE_COMMANDS); i++) {
        if (id == CODE_COMMANDS[i].id) {
            return &CODE_COMMANDS[i];
        }
    }
    return NULL;
}

bool UICodeEditor::focusCommandState(UICommandId id, bool *enabled) const
{
    const CodeCommand *c = codeCommand(id);
    if (c == NULL) {
        return UITextArea::focusCommandState(id, enabled);
    }
    *enabled = (this->*c->enabled)();
    return true;
}

void UICodeEditor::runFocusCommand(UICommandId id)
{
    const CodeCommand *c = codeCommand(id);
    if (c == NULL) {
        UITextArea::runFocusCommand(id);
    } else if ((this->*c->enabled)()) {
        (this->*c->run)();
    }
}

/* ---- Extend and Shrink selection (D-081) ---------------------------------------------- */

bool UICodeEditor::selectionsAre(const UITextSelection *list, int count) const
{
    const UITextEditor &e = editor();
    if (count != e.selectionCount()) {
        return false;
    }
    for (int i = 0; i < count; i++) {
        const UITextSelection &s = e.selection((e.primaryIndex() + 1 + i) % count);
        if (!(s.anchor == list[i].anchor && s.cursor == list[i].cursor)) {
            return false;
        }
    }
    return true;
}

/* The others first: the last added is the primary. */
void UICodeEditor::setSelections(const UITextSelection *list, int count)
{
    mutableEditor().select(list[0].anchor, list[0].cursor);
    for (int i = 1; i < count; i++) {
        mutableEditor().addSelection(list[i].anchor, list[i].cursor);
    }
    updated();
}

/* The editor's selections, the primary last, into `out` (UITextSelection). */
static void currentSelections(const UITextEditor &e, CoreArray *out)
{
    core_array_clear(out);
    for (int i = 0; i < e.selectionCount(); i++) {
        core_array_append(out, &e.selection((e.primaryIndex() + 1 + i) % e.selectionCount()));
    }
}

void UICodeEditor::extendSelection()
{
    const UITextEditor &e = editor();
    UICodeScan          scan(*this);
    CoreArray           grown;
    bool                any = false;

    if (!selectionsAre(CORE_ARRAY_DATA(&_extended, UITextSelection), (int)_extended.count)) {
        core_array_clear(&_extendSteps);   /* moved since: a new start */
        core_array_clear(&_extendCounts);
    }
    core_array_init(&grown, sizeof(UITextSelection));
    currentSelections(e, &grown);
    for (size_t i = 0; i < grown.count; i++) {
        UITextSelection *s = CORE_ARRAY_AT(&grown, UITextSelection, i);
        UITextPos        from = s->anchor < s->cursor ? s->anchor : s->cursor;
        UITextPos        to = s->anchor < s->cursor ? s->cursor : s->anchor;
        any = scan.extend(from, to, s) || any;
    }
    if (any) {
        int count = e.selectionCount();
        for (int i = 0; i < count; i++) {
            core_array_append(&_extendSteps, &e.selection((e.primaryIndex() + 1 + i) % count));
        }
        core_array_append(&_extendCounts, &count);
        setSelections(CORE_ARRAY_DATA(&grown, UITextSelection), (int)grown.count);
        currentSelections(e, &_extended);
    }
    core_array_fini(&grown);
}

bool UICodeEditor::canShrink() const
{
    return _extendCounts.count > 0 &&
           selectionsAre(CORE_ARRAY_DATA(&_extended, UITextSelection), (int)_extended.count);
}

void UICodeEditor::shrinkSelection()
{
    int    count = *CORE_ARRAY_AT(&_extendCounts, int, _extendCounts.count - 1);
    size_t first = _extendSteps.count - (size_t)count;
    setSelections(CORE_ARRAY_AT(&_extendSteps, UITextSelection, first), count);
    _extendSteps.count = first;
    _extendCounts.count--;
    currentSelections(editor(), &_extended);
}

/* ---- Events ------------------------------------------------------------ */

/* The completion popup takes its keys first; whatever else the key did,
 * it then follows the word. */
bool UICodeEditor::onKey(const UIKeyEvent &e)
{
    bool handled;
    if (_completion && _completion->editorKey(e)) {
        return true;
    }
    if (_hint && e.scancode == PLAT_SCANCODE_ESCAPE && !e.modifiers) {
        closeParameterInfo();
        return true;
    }
    handled = editKey(e);
    if (_completion) {
        _completion->wordChanged();
    }
    updateParameterInfo(false);
    return handled;
}

bool UICodeEditor::editKey(const UIKeyEvent &e)
{
    bool shift = (e.modifiers & PLAT_MOD_SHIFT) != 0;

    if ((e.modifiers & (PLAT_MOD_ALT | PLAT_MOD_CTRL)) || readOnly()) {
        return UITextArea::onKey(e);
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_TAB:
        if (shift) {
            mutableEditor().outdent(_indentWithTabs);
        } else {
            mutableEditor().indent(_indentWithTabs);
        }
        updated();
        return true;
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER:
        mutableEditor().newLine(_autoIndent);
        updated();
        return true;
    default:
        return UITextArea::onKey(e);
    }
}

bool UICodeEditor::onText(uint32_t codepoint, uint32_t modifiers)
{
    if (!UITextArea::onText(codepoint, modifiers)) {
        return false;
    }
    if (_completion) {
        _completion->wordChanged();
    } else if (_assist && startsCompletion(codepoint)) {
        _completion = UICompletionPopup::open(this, _assist, true);
    }
    updateParameterInfo(codepoint == '(' || codepoint == ',');
    return true;
}

bool UICodeEditor::onMouse(const UIMouseEvent &e)
{
    UIRect text = textRect();

    if (_completion && (e.kind == UI_MOUSE_DOWN || e.kind == UI_MOUSE_WHEEL)) {
        _completion->close();
    }
    if (e.kind == UI_MOUSE_DOWN || e.kind == UI_MOUSE_WHEEL) {
        closeParameterInfo();
    }
    if (e.kind == UI_MOUSE_DOWN && e.button == PLAT_MOUSE_LEFT && e.x < text.x &&
        e.y < text.bottom()) {
        UITextPos at = positionAt(text.x, e.y);
        UIRect    row = cellRect(at);
        if (showsFolds() && e.x >= text.x - look()->gutterFoldWidth() && e.y >= row.y &&
            e.y < row.bottom() && toggleFold(at.line)) {   /* the fold markers' column */
            return true;
        }
        if (_gutterListener && e.x < look()->gutterMarkWidth()) {
            if (e.y >= row.y && e.y < row.bottom()) {   /* a line, not below the text */
                _gutterListener->gutterClicked(this, at.line);
            }
            return true;
        }
        setFocus();
        _lineDrag = at.line;
        selectLines(at.line, at.line);
        return true;
    }
    if (_lineDrag >= 0 && e.kind == UI_MOUSE_MOVE) {
        selectLines(_lineDrag, positionAt(text.x, e.y).line);
        return true;
    }
    if (_lineDrag >= 0 && e.kind == UI_MOUSE_UP) {
        _lineDrag = -1;
        return true;
    }
    if (e.kind == UI_MOUSE_DOWN && e.button == PLAT_MOUSE_LEFT &&
        (e.modifiers & PLAT_MOD_CTRL) && _assist && text.contains(e.x, e.y)) {
        UITextPos at = positionAt(e.x, e.y);
        setFocus();
        select(at, at);
        _assist->goToDeclaration(at);
        return true;
    }
    return UITextArea::onMouse(e);
}

void UICodeEditor::onFocusChanged(bool focused)
{
    if (!focused && _completion) {
        _completion->close();
    }
    if (!focused) {
        closeParameterInfo();
    }
    UITextArea::onFocusChanged(focused);
}

void UICodeEditor::layout()
{
    UITextArea::layout();
    if (_completion) {
        _completion->wordChanged();   /* placed again */
    }
    updateParameterInfo(false);
}
