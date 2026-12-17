#include "ui/widgets/UITextArea.h"

#include "ui/text/UITextColumns.h"

#include <string.h>

UITextArea::UITextArea(int maxChars)
    : UITextEdit(maxChars, true), _vbar(new UIScrollBar(UI_VERTICAL)),
      _hbar(new UIScrollBar(UI_HORIZONTAL)), _down(this, this), _across(this, this),
      _reveal(false), _center(false), _centerBelow(0), _barsWhenNeeded(false), _showV(true),
      _showH(true),
      _whitespaces(false), _rows(NULL)
{
    core_array_init(&_decoded, sizeof(uint32_t));
    core_array_init(&_marks, sizeof(int));
    core_array_init(&_lineSels, sizeof(int));
    core_array_init(&_lineCursors, sizeof(int));
    core_array_init(&_problems, sizeof(UIProblemSpan));
    core_array_init(&_colors, sizeof(UIRole));
    core_array_init(&_blanks, sizeof(int));
    core_array_init(&_guides, sizeof(int));
    core_array_init(&_braces, sizeof(int));
    _vbar->setBackground(UI_ROLE_INPUT_BG);
    _hbar->setBackground(UI_ROLE_INPUT_BG);
    addChild(_vbar);
    addChild(_hbar);
}

UITextArea::~UITextArea()
{
    core_array_fini(&_decoded);
    core_array_fini(&_marks);
    core_array_fini(&_lineSels);
    core_array_fini(&_lineCursors);
    core_array_fini(&_problems);
    core_array_fini(&_colors);
    core_array_fini(&_blanks);
    core_array_fini(&_guides);
    core_array_fini(&_braces);
}

/* ---- Geometry and scrolling -------------------------------------------- */

UIRect UITextArea::textRect() const
{
    const UILook *l = look();
    int bar = l ? l->scrollBarThickness() : 1, gutter = gutterWidth();
    return UIRect(gutter, 0, CORE_MAX(rect().w - (_showV ? bar : 0) - gutter, 0),
                  CORE_MAX(rect().h - (_showH ? bar : 0), 0));
}

void UITextArea::setScrollBarsWhenNeeded(bool whenNeeded)
{
    _barsWhenNeeded = whenNeeded;
    syncBars();
}

/* Which bars show (all, or those whose content does not fit: a bar takes
 * room from the other axis), and where. */
void UITextArea::placeBars()
{
    const UILook *l = look();
    int bar = l ? l->scrollBarThickness() : 1;
    bool v = true, h = true;
    if (_barsWhenNeeded && l) {
        int high = rowCount() * lineHeight(), wide = (widest() + 1) * charWidth();
        int w = rect().w - gutterWidth();
        v = high > rect().h;
        h = wide > w - (v ? bar : 0);
        v = v || (h && high > rect().h - bar);
    }
    if (v != _showV || h != _showH) {
        _showV = v;
        _showH = h;
        _vbar->setVisible(v);
        _hbar->setVisible(h);
        invalidate();
    }
    _vbar->setRect(UIRect(rect().w - bar, 0, bar, CORE_MAX(rect().h - (h ? bar : 0), 0)));
    _hbar->setRect(UIRect(0, rect().h - bar, CORE_MAX(rect().w - (v ? bar : 0), 0), bar));
}

int UITextArea::gutterWidth() const
{
    return 0;
}

void UITextArea::paintGutter(UIPaintContext &ctx, const UIRect &row, int line)
{
    CORE_UNUSED(ctx);
    CORE_UNUSED(row);
    CORE_UNUSED(line);
}

void UITextArea::lineColors(int line, int columns, CoreArray *out)
{
    CORE_UNUSED(line);
    CORE_UNUSED(columns);
    CORE_UNUSED(out);
}

void UITextArea::lineGuides(int line, CoreArray *guides, CoreArray *braces, int *margin)
{
    CORE_UNUSED(line);
    CORE_UNUSED(guides);
    CORE_UNUSED(braces);
    *margin = -1;
}

void UITextArea::setShowWhitespaces(bool show)
{
    _whitespaces = show;
    invalidate();
}

void UITextArea::lineMarks(int line, CoreArray *out)
{
    CORE_UNUSED(line);
    CORE_UNUSED(out);
}

void UITextArea::lineProblems(int line, CoreArray *out)
{
    CORE_UNUSED(line);
    CORE_UNUSED(out);
}

void UITextArea::lineStyle(int line, UITextLineView &v, bool *showSelection) const
{
    CORE_UNUSED(line);
    v.fg = effectivelyEnabled() ? UI_ROLE_INPUT_FG : UI_ROLE_INPUT_DISABLED;
    v.bg = UI_ROLE_INPUT_BG;
    v.selFg = UI_ROLE_INPUT_SELECTED_FG;
    v.selBg = UI_ROLE_INPUT_SELECTED_BG;
    *showSelection = hasFocus();
}

int UITextArea::lineHeight() const
{
    const UILook *l = look();
    return l ? l->lineHeight() : 1;
}

int UITextArea::charWidth() const
{
    const UILook *l = look();
    return l ? l->charWidth() : 1;
}

int UITextArea::visibleLines() const
{
    return CORE_MAX(textRect().h / lineHeight(), 1);
}

int UITextArea::visibleColumns() const
{
    return CORE_MAX(textRect().w / charWidth(), 1);
}

int UITextArea::firstLine() const
{
    return lineOf(CORE_MIN(_down.position() / lineHeight(), rowCount() - 1));
}

int UITextArea::firstColumn() const
{
    return _across.position() / charWidth();
}

void UITextArea::onTextChanged(const UITextChange &change)
{
    _widths.update(buffer(), change, editor().tabWidth());
}

void UITextArea::setRows(const UITextRows *rows)
{
    _rows = rows;
    mutableEditor().setRows(rows);
    rowsChanged();
}

void UITextArea::rowsChanged()
{
    syncBars();
    invalidate();
}

UITextArea::ViewTop UITextArea::viewTop() const
{
    ViewTop top;
    int     lh = lineHeight(), row = CORE_MIN(_down.position() / lh, rowCount() - 1);
    top.line = lineOf(CORE_MAX(row, 0));
    top.offset = _down.position() - rowOf(top.line) * lh;
    return top;
}

void UITextArea::keepView(const ViewTop &top)
{
    int line = CORE_CLAMP(top.line, 0, lineCount() - 1), row = rowOf(line);
    syncBars();
    _down.jumpTo(CORE_MAX(row * lineHeight() + (lineOf(row) == line ? top.offset : 0), 0));
}

void UITextArea::insertedStyle(int row, UITextLineView &v) const
{
    CORE_UNUSED(row);
    v.fg = UI_ROLE_EDITOR_FG;
    v.bg = UI_ROLE_EDITOR_INSERTED;
    v.selFg = UI_ROLE_EDITOR_SELECTED_FG;
    v.selBg = UI_ROLE_EDITOR_SELECTED_BG;
}

int UITextArea::widest()
{
    return CORE_MAX(_widths.widest(), insertedColumns());
}

int UITextArea::insertedColumns() const
{
    return 0;
}

void UITextArea::insertedColors(int row, CoreStr text, int columns, CoreArray *out)
{
    CORE_UNUSED(row);
    CORE_UNUSED(text);
    CORE_UNUSED(columns);
    CORE_UNUSED(out);
}

void UITextArea::insertedProblems(int row, CoreStr text, CoreArray *out)
{
    CORE_UNUSED(row);
    CORE_UNUSED(text);
    CORE_UNUSED(out);
}

bool UITextArea::foldedAfter(int line) const
{
    CORE_UNUSED(line);
    return false;
}

void UITextArea::showCursors()
{
}

void UITextArea::remeasure()
{
    _widths.reset(buffer(), editor().tabWidth());
    syncBars();
    invalidate();
}

/* The content is every line, and one column more than the widest (the
 * cursor goes after its end); the bars show the positions in units. */
void UITextArea::syncBars()
{
    UIRect r;
    placeBars();
    r = textRect();
    int lh = lineHeight(), cw = charWidth();
    _down.setMaximum(rowCount() * lh - r.h);
    _across.setMaximum((widest() + 1) * cw - r.w);
    _vbar->setRange(0, _down.maximum(), CORE_MAX(r.h, 1));
    _hbar->setRange(0, _across.maximum(), CORE_MAX(r.w, 1));
    _vbar->setStep(lh);
    _hbar->setStep(cw);
    _vbar->setValue(_down.position());
    _hbar->setValue(_across.position());
}

void UITextArea::scrollerMoved(UIScroller &scroller)
{
    (&scroller == &_down ? _vbar : _hbar)->setValue(scroller.position());
    invalidate();
}

void UITextArea::scrollTo(int line, int column)
{
    syncBars();
    _down.jumpTo(rowOf(line) * lineHeight());
    _across.jumpTo(column * charWidth());
}

/* Brings `[start, start + len)` into a view `view` long that is going to
 * `scroller`'s target. */
static void bringIntoView(UIScroller &scroller, int start, int len, int view, bool smooth)
{
    int at = scroller.target(), to = at;
    if (start < at) {
        to = start;
    } else if (start + len > at + view) {
        to = start + len - view;
    }
    if (smooth) {
        scroller.glideTo(to);
    } else {
        scroller.jumpTo(to);
    }
}

/* Without a look or a size there is nothing to measure the view with:
 * the cursor is brought into view once laid out. */
void UITextArea::reveal(bool smooth)
{
    int row, column;
    UIRect r = textRect();
    showCursors();
    row = rowOf(cursor().line);
    column = editor().column(cursor());
    _reveal = !look() || r.empty();
    if (_reveal) {
        return;
    }
    syncBars();   /* the text may have grown */
    bringIntoView(_down, row * lineHeight(), lineHeight(), r.h, smooth);
    bringIntoView(_across, column * charWidth(), charWidth(), r.w, smooth);
}

void UITextArea::scrollToCursor()
{
    reveal(true);
}

void UITextArea::centerCursor(int below)
{
    UIRect r = textRect();
    int    lh = lineHeight(), y, top = _down.target();
    showCursors();
    y = (rowOf(cursor().line) + below) * lh;
    _centerBelow = below;
    _center = !look() || r.empty();
    if (_center) {
        _reveal = true;   /* once laid out */
        return;
    }
    syncBars();
    if (y < top + lh || y + 2 * lh > top + r.h) {   /* not shown, or on an edge line */
        _down.jumpTo(CORE_MAX(y - (r.h - lh) / 2, 0));
    }
    bringIntoView(_across, editor().column(cursor()) * charWidth(), charWidth(), r.w, false);
}

int UITextArea::rowAt(int y) const
{
    int h = textRect().h, lh = lineHeight(), top = _down.position();
    return y < 0 ? top / lh - 1 : y >= h ? (top + h) / lh : (top + y) / lh;
}

int UITextArea::columnAt(int x) const
{
    int w = textRect().w, cw = charWidth(), left = _across.position();
    x -= textRect().x;
    return x < 0 ? left / cw - 1 : x >= w ? (left + w) / cw : (left + x) / cw;
}

UITextPos UITextArea::positionAt(int x, int y) const
{
    int row = CORE_CLAMP(rowAt(y), 0, rowCount() - 1);
    return editor().atColumn(lineOf(row), CORE_MAX(columnAt(x), 0));
}

UIRect UITextArea::cellRect(UITextPos pos) const
{
    int lh = lineHeight(), cw = charWidth();
    return UIRect(textRect().x + editor().column(pos) * cw - _across.position(),
                  rowOf(pos.line) * lh - _down.position(), cw, lh);
}

UIPoint UITextArea::contextMenuPoint() const
{
    UIRect at = cellRect(cursor());
    return UIPoint(at.x, at.bottom());
}

void UITextArea::layout()
{
    syncBars();   /* places the bars, re-clamps to the new size */
    if (_reveal) {
        reveal(false);   /* shown already there, not sliding */
    }
    if (_center) {
        centerCursor(_centerBelow);
    }
}

/* ---- Painting ---------------------------------------------------------- */

/* The line's code points into _decoded, a tab as spaces to its stop, up
 * to `columns` columns (those shown). */
void UITextArea::decodeLine(int line, int columns)
{
    decodeText(buffer().line(line), columns);
}

void UITextArea::decodeText(CoreStr text, int columns)
{
    int     tab = editor().tabWidth();
    size_t  i = 0;

    core_array_clear(&_decoded);
    core_array_clear(&_blanks);
    while (i < text.len && (int)_decoded.count < columns) {
        uint32_t cp;
        int      at = (int)_decoded.count;
        i += core_utf8_decode(text.ptr + i, text.len - i, &cp);
        if (cp == '\t' && tab > 0) {
            int n = tab - at % tab, k;
            uint32_t *spaces = (uint32_t *)core_array_push_n(&_decoded, (size_t)n);
            for (k = 0; k < n; k++) {
                spaces[k] = ' ';
            }
            if (_whitespaces) {
                spaces[0] = 0x2192;   /* → */
            }
        } else {
            if (cp == ' ' && _whitespaces) {
                cp = 0x00B7;   /* · */
            }
            core_array_append(&_decoded, &cp);
        }
        if (_whitespaces && (cp == '\t' || cp == 0x00B7)) {
            core_array_append(&_blanks, &at);
        }
    }
}

UIRole *UITextArea::ownColors(UITextLineView *v)
{
    if (!v->colors) {
        UIRole *fill;
        int     k;
        core_array_clear(&_colors);
        fill = (UIRole *)core_array_push_n(&_colors, (size_t)v->len);
        for (k = 0; k < v->len; k++) {
            fill[k] = v->fg;
        }
        v->colors = fill;
    }
    return CORE_ARRAY_DATA(&_colors, UIRole);
}

void UITextArea::colorBlanks(UITextLineView *v)
{
    UIRole *roles;
    size_t  i;
    if (_blanks.count == 0) {
        return;
    }
    roles = ownColors(v);
    for (i = 0; i < _blanks.count; i++) {
        roles[*CORE_ARRAY_AT(&_blanks, int, i)] = UI_ROLE_EDITOR_WHITESPACE;
    }
}

/* A blank, then "..." in EDITOR_FOLDED, when the whole line was decoded. */
void UITextArea::appendFolded(UITextLineView *v, int columns)
{
    static const uint32_t DOTS[] = { ' ', '.', '.', '.' };
    int     n = (int)CORE_ARRAY_COUNT(DOTS), k;
    UIRole *roles;
    if (v->len >= columns) {
        return;
    }
    ownColors(v);
    _colors.count = (size_t)v->len;   /* a line's colors may go past its text */
    memcpy(core_array_push_n(&_decoded, (size_t)n), DOTS, sizeof(DOTS));
    roles = (UIRole *)core_array_push_n(&_colors, (size_t)n);
    for (k = 0; k < n; k++) {
        roles[k] = k == 0 ? v->fg : UI_ROLE_EDITOR_FOLDED;
    }
    v->chars = CORE_ARRAY_DATA(&_decoded, uint32_t);
    v->colors = CORE_ARRAY_DATA(&_colors, UIRole);
    v->len += n;
}

/* The lines inside the text's own frame, so a line or a character shown
 * in part at an edge is cut there; whole characters from the first column
 * shown, moved left by what is scrolled past it. The gutter scrolls with
 * the lines, not across. */
void UITextArea::paint(UIPaintContext &ctx)
{
    const UILook *l = ctx.look;
    UIRect r = textRect();
    int lh = lineHeight(), cw = charWidth(), bar = l->scrollBarThickness();
    int top = _down.position(), left = _across.position();
    int row = top / lh, y = row * lh - top, x = -(left % cw);   /* in the text's frame */
    int shown = left / cw + (r.w + cw - 1) / cw + 1;   /* columns to decode */
    UIRect gutter(0, 0, r.x, r.h);
    UITextLineView v;
    bool showSelection;

    v.first = left / cw;
    v.state = UILook::controlState(*this, false);
    for (; y < r.h; y += lh, row++) {
        bool    real = row < rowCount();
        int     line = real ? lineOf(row) : lineCount();
        CoreStr inserted;
        if (real && _rows && _rows->insertedText(row, &inserted)) {
            paintInserted(ctx, row, inserted, UIRect(x, y, r.w - x, lh), gutter, shown, v);
            continue;
        }
        lineStyle(real ? line : -1, v, &showSelection);
        v.chars = NULL;
        v.len = 0;
        v.selections = NULL;
        v.selectionCount = 0;
        v.cursors = NULL;
        v.cursorCount = 0;
        v.marks = NULL;
        v.markCount = 0;
        v.problems = NULL;
        v.problemCount = 0;
        v.colors = NULL;
        v.guides = NULL;
        v.guideCount = 0;
        v.braces = NULL;
        v.braceCount = 0;
        v.margin = -1;
        if (real) {
            core_array_clear(&_marks);
            lineMarks(line, &_marks);
            v.marks = CORE_ARRAY_DATA(&_marks, int);
            v.markCount = (int)_marks.count / 2;
            core_array_clear(&_problems);
            lineProblems(line, &_problems);
            v.problems = CORE_ARRAY_DATA(&_problems, UIProblemSpan);
            v.problemCount = (int)_problems.count;
            decodeLine(line, shown);
            v.chars = CORE_ARRAY_DATA(&_decoded, uint32_t);
            v.len = (int)_decoded.count;
            core_array_clear(&_colors);
            lineColors(line, v.len, &_colors);
            v.colors = _colors.count >= (size_t)v.len && v.len > 0
                           ? CORE_ARRAY_DATA(&_colors, UIRole)
                           : NULL;
            colorBlanks(&v);
            lineSelections(line, v.len, showSelection, &v);
            if (foldedAfter(line)) {
                appendFolded(&v, shown);
            }
        }
        core_array_clear(&_guides);
        core_array_clear(&_braces);
        lineGuides(real ? line : -1, &_guides, &_braces, &v.margin);   /* the margin below too */
        v.guides = CORE_ARRAY_DATA(&_guides, int);
        v.guideCount = (int)_guides.count;
        v.braces = CORE_ARRAY_DATA(&_braces, int);
        v.braceCount = (int)_braces.count;
        if (gutter.w > 0) {
            ctx.painter->pushFrame(gutter);
            paintGutter(ctx, UIRect(0, y, gutter.w, lh), real ? line : -1);
            ctx.painter->popFrame();
        }
        ctx.painter->pushFrame(r);
        l->paintTextLine(ctx, UIRect(x, y, r.w - x, lh), v);
        ctx.painter->popFrame();
    }
    if (_showV && _showH) {
        l->paintScrollCorner(ctx, UIRect(r.right(), r.bottom(), bar, bar));
    }
}

/* An inserted row (UITextRows::insertedText): its text in its colors and problems on its own
 * background, no number, guides, selection or cursor. */
void UITextArea::paintInserted(UIPaintContext &ctx, int row, CoreStr text, const UIRect &at,
                               UIRect gutter, int shown, UITextLineView &v)
{
    insertedStyle(row, v);
    v.selections = NULL;
    v.selectionCount = 0;
    v.cursors = NULL;
    v.cursorCount = 0;
    v.marks = NULL;
    v.markCount = 0;
    core_array_clear(&_problems);
    insertedProblems(row, text, &_problems);
    v.problems = CORE_ARRAY_DATA(&_problems, UIProblemSpan);
    v.problemCount = (int)_problems.count;
    v.guides = NULL;
    v.guideCount = 0;
    v.braces = NULL;
    v.braceCount = 0;
    v.margin = -1;
    decodeText(text, shown);
    v.chars = CORE_ARRAY_DATA(&_decoded, uint32_t);
    v.len = (int)_decoded.count;
    core_array_clear(&_colors);
    insertedColors(row, text, v.len, &_colors);
    v.colors = _colors.count >= (size_t)v.len && v.len > 0 ? CORE_ARRAY_DATA(&_colors, UIRole)
                                                           : NULL;
    colorBlanks(&v);
    if (gutter.w > 0) {
        ctx.painter->pushFrame(gutter);
        paintGutter(ctx, UIRect(0, at.y, gutter.w, at.h), -1);
        ctx.painter->popFrame();
    }
    ctx.painter->pushFrame(textRect());
    ctx.look->paintTextLine(ctx, at, v);
    ctx.painter->popFrame();
}

/* The selections and cursors of every caret on `line` (its text `len` columns long) into
 * the view, from the selections in text order. */
void UITextArea::lineSelections(int line, int len, bool showSelection, UITextLineView *v)
{
    const UITextEditor &e = editor();
    int                 i;
    core_array_clear(&_lineSels);
    core_array_clear(&_lineCursors);
    for (i = 0; i < e.selectionCount(); i++) {
        const UITextSelection &s = e.selection(i);
        UITextPos a = s.anchor < s.cursor ? s.anchor : s.cursor;
        UITextPos b = s.anchor < s.cursor ? s.cursor : s.anchor;
        if (showSelection && a.line <= line && b.line >= line && !(a == b)) {
            /* selected columns; column len is the line break */
            int begin = a.line < line ? 0 : e.column(a);
            int end = b.line > line ? len + 1 : e.column(b);
            core_array_append(&_lineSels, &begin);
            core_array_append(&_lineSels, &end);
        }
        if (s.cursor.line == line) {
            int column = e.column(s.cursor);
            core_array_append(&_lineCursors, &column);
        }
    }
    v->selections = CORE_ARRAY_DATA(&_lineSels, int);
    v->selectionCount = (int)_lineSels.count / 2;
    v->cursors = CORE_ARRAY_DATA(&_lineCursors, int);
    v->cursorCount = (int)_lineCursors.count;
}

/* ---- Line and caret commands ----------------------------------------------------- */

static void runDuplicate(UITextEditor &e) { e.duplicate(); }
static void runDeleteLine(UITextEditor &e) { e.deleteLines(); }
static void runLineUp(UITextEditor &e) { e.moveLinesBy(-1); }
static void runLineDown(UITextEditor &e) { e.moveLinesBy(1); }
static void runCaretAbove(UITextEditor &e) { e.addCaretsBy(-1); }
static void runCaretBelow(UITextEditor &e) { e.addCaretsBy(1); }
static void runNextOccurrence(UITextEditor &e) { e.addNextOccurrence(); }
static void runAllOccurrences(UITextEditor &e) { e.selectAllOccurrences(); }

static const struct {
    const char *id;
    void (*run)(UITextEditor &e);
    bool        edits;   /* changes the text: not while read-only */
} AREA_COMMANDS[] = {
    { UI_COMMAND_DUPLICATE, runDuplicate, true },
    { UI_COMMAND_DELETE_LINE, runDeleteLine, true },
    { UI_COMMAND_MOVE_LINE_UP, runLineUp, true },
    { UI_COMMAND_MOVE_LINE_DOWN, runLineDown, true },
    { UI_COMMAND_CARET_ABOVE, runCaretAbove, false },
    { UI_COMMAND_CARET_BELOW, runCaretBelow, false },
    { UI_COMMAND_NEXT_OCCURRENCE, runNextOccurrence, false },
    { UI_COMMAND_ALL_OCCURRENCES, runAllOccurrences, false },
};

static int areaCommand(UICommandId id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(AREA_COMMANDS); i++) {
        if (id == AREA_COMMANDS[i].id) {
            return (int)i;
        }
    }
    return -1;
}

bool UITextArea::focusCommandState(UICommandId id, bool *enabled) const
{
    int k = areaCommand(id);
    if (k < 0) {
        return UITextEdit::focusCommandState(id, enabled);
    }
    *enabled = !(AREA_COMMANDS[k].edits && readOnly());
    return true;
}

void UITextArea::runFocusCommand(UICommandId id)
{
    int k = areaCommand(id);
    if (k < 0) {
        UITextEdit::runFocusCommand(id);
        return;
    }
    AREA_COMMANDS[k].run(mutableEditor());
    updated();
}

/* ---- Events ------------------------------------------------------------ */

void UITextArea::moveLines(int lines, bool extend)
{
    mutableEditor().moveLines(lines, extend);
    updated();
}

bool UITextArea::onKey(const UIKeyEvent &e)
{
    bool shift = (e.modifiers & PLAT_MOD_SHIFT) != 0;
    int page = CORE_MAX(visibleLines() - 1, 1);

    if (e.modifiers & (PLAT_MOD_ALT | PLAT_MOD_CTRL)) {
        return UITextEdit::onKey(e);
    }
    if (e.scancode == PLAT_SCANCODE_ESCAPE && !e.modifiers && mutableEditor().keepPrimary()) {
        updated();   /* the other carets go (IntelliJ's Esc) */
        return true;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_UP:
        moveLines(-1, shift);
        return true;
    case PLAT_SCANCODE_DOWN:
        moveLines(1, shift);
        return true;
    case PLAT_SCANCODE_PAGEUP:
        _down.glideBy(-page * lineHeight());
        moveLines(-page, shift);
        return true;
    case PLAT_SCANCODE_PAGEDOWN:
        _down.glideBy(page * lineHeight());
        moveLines(page, shift);
        return true;
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER: {
        if (readOnly()) {
            return false;   /* a read-only area leaves Enter to its parents */
        }
        insertText("\n", 1, UITextHistory::OTHER);
        return true;
    }
    default:
        return UITextEdit::onKey(e);
    }
}

bool UITextArea::onMouse(const UIMouseEvent &e)
{
    if (e.kind == UI_MOUSE_WHEEL) {
        if (e.modifiers & PLAT_MOD_SHIFT) {
            _across.glideBy(UIScrollBar::wheelDelta(e.wheelDy) * charWidth());
        } else {
            _down.glideBy(UIScrollBar::wheelDelta(e.wheelDy) * lineHeight());
            _across.glideBy(UIScrollBar::wheelDeltaAcross(e.wheelDx) * charWidth());
        }
        return true;
    }
    if (e.kind == UI_MOUSE_DOWN && !textRect().contains(e.x, e.y)) {
        return false;   /* the corner between the bars */
    }
    return UITextEdit::onMouse(e);
}

bool UITextArea::onNotify(const UINotification &n)
{
    if (n.kind != UI_NOTIFY_CHANGED) {
        return false;
    }
    if (n.source == _vbar) {
        _down.jumpTo(_vbar->value());
        return true;
    }
    if (n.source == _hbar) {
        _across.jumpTo(_hbar->value());
        return true;
    }
    return false;
}

void UITextArea::convertUnits(const UIStyleChange &change)
{
    int maxY = change.units.y(_down.maximum()), posY = change.units.y(_down.position());
    int maxX = change.units.x(_across.maximum()), posX = change.units.x(_across.position());
    UITextEdit::convertUnits(change);
    _down.setMaximum(maxY);
    _down.jumpTo(posY);
    _across.setMaximum(maxX);
    _across.jumpTo(posX);
}

UISize UITextArea::preferredSize() const
{
    const UILook *l = look();
    UISize text = textSize(UISize(40, 8));
    int bar;
    if (!l) {
        return size();
    }
    bar = l->scrollBarThickness();
    return UISize(text.w * charWidth() + bar, text.h * lineHeight() + bar);
}

UISize UITextArea::minimumSize() const
{
    const UILook *l = look();
    UISize want = preferredSize();
    if (!l) {
        return want;
    }
    int bar = l->scrollBarThickness();
    return UISize(CORE_MIN(10 * charWidth() + bar, want.w),
                  CORE_MIN(2 * lineHeight() + bar, want.h));
}

bool UITextArea::expanding(UIOrientation o) const
{
    CORE_UNUSED(o);
    return true;
}
