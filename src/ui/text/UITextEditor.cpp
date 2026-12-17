/*
 * ui/text/UITextEditor.cpp - Cursors, moves and edits on the text model
 * (see the header).
 */
#include "ui/text/UITextEditor.h"

#include "ui/text/UITextColumns.h"
#include "ui/text/UITextSearch.h"

#include <string.h>

enum { DEFAULT_TAB_WIDTH = 4 };

static UITextPos selBegin(const UITextSelection &s)
{
    return s.anchor < s.cursor ? s.anchor : s.cursor;
}

static UITextPos selEnd(const UITextSelection &s)
{
    return s.anchor < s.cursor ? s.cursor : s.anchor;
}

static UITextSelection makeSelection(UITextPos anchor, UITextPos cursor)
{
    UITextSelection s;
    s.anchor = anchor;
    s.cursor = cursor;
    return s;
}

UITextEditor::UITextEditor(UITextBuffer &buffer, UITextHistory &history)
    : _buffer(buffer), _history(history), _rows(NULL), _primary(0), _tabWidth(DEFAULT_TAB_WIDTH),
      _indentWidth(DEFAULT_TAB_WIDTH)
{
    core_array_init(&_selections, sizeof(UITextSelection));
    core_array_init(&_goals, sizeof(int));
    core_array_init(&_ranges, sizeof(UITextSelection));
    core_array_init(&_pieces, sizeof(Piece));
    core_array_init(&_lines, sizeof(LineEdit));
    core_strbuf_init(&_texts);
    core_array_init(&_undone, sizeof(UITextSelection));
    select(uiTextPos(0, 0), uiTextPos(0, 0));
}

UITextEditor::~UITextEditor()
{
    core_array_fini(&_selections);
    core_array_fini(&_goals);
    core_array_fini(&_ranges);
    core_array_fini(&_pieces);
    core_array_fini(&_lines);
    core_strbuf_fini(&_texts);
    core_array_fini(&_undone);
}

void UITextEditor::setText(const char *text, size_t length, UITextPos cursor)
{
    _buffer.setText(text, length);
    _history.clear(true);
    select(cursor, cursor);
}

/* ---- Selections ---------------------------------------------------------- */

const UITextSelection &UITextEditor::selection(int index) const
{
    return *CORE_ARRAY_AT(&_selections, UITextSelection, (size_t)index);
}

UITextSelection &UITextEditor::at(int index)
{
    return *CORE_ARRAY_AT(&_selections, UITextSelection, (size_t)index);
}

int &UITextEditor::goal(int index)
{
    return *CORE_ARRAY_AT(&_goals, int, (size_t)index);
}

void UITextEditor::clearGoals()
{
    int i;
    for (i = 0; i < selectionCount(); ++i) {
        goal(i) = -1;
    }
}

bool UITextEditor::hasSelectedText() const
{
    int i;
    for (i = 0; i < selectionCount(); ++i) {
        if (selection(i).anchor != selection(i).cursor) {
            return true;
        }
    }
    return false;
}

void UITextEditor::select(UITextPos anchor, UITextPos cursor)
{
    core_array_clear(&_selections);
    core_array_clear(&_goals);
    _primary = 0;
    addSelection(anchor, cursor);
}

void UITextEditor::addSelection(UITextPos anchor, UITextPos cursor)
{
    UITextSelection s = makeSelection(_buffer.clamp(anchor), _buffer.clamp(cursor));
    int             none = -1;

    core_array_append(&_selections, &s);
    core_array_append(&_goals, &none);
    _primary = selectionCount() - 1;
    normalize();
}

void UITextEditor::selectAll()
{
    select(uiTextPos(0, 0), _buffer.end());
}

void UITextEditor::selectWord(UITextPos at)
{
    UITextPos a = _buffer.clamp(at), b = a;
    bool      word = isWordChar(charAt(a)) || (a.column > 0 && isWordChar(charAt(prev(a))));

    /* A word, or the run of other characters on the line. */
    while (a.column > 0 && isWordChar(charAt(prev(a))) == word) {
        a = prev(a);
    }
    while (b.column < _buffer.lineLength(b.line) && isWordChar(charAt(b)) == word) {
        b = next(b);
    }
    select(a, b);
}

void UITextEditor::selectLine(UITextPos at)
{
    int line = _buffer.clamp(at).line;
    select(uiTextPos(line, 0), line + 1 < _buffer.lineCount() ? uiTextPos(line + 1, 0)
                                                               : _buffer.end());
}

/* Selections in text order; two that overlap, or two cursors at the same
 * place, become one that covers both and keeps the direction of the first.
 * Few cursors are expected (tens), so an insertion sort does. */
void UITextEditor::normalize()
{
    UITextSelection *s = CORE_ARRAY_DATA(&_selections, UITextSelection);
    int             *g = CORE_ARRAY_DATA(&_goals, int);
    int              n = selectionCount(), i, j, out;

    for (i = 1; i < n; ++i) {
        UITextSelection key = s[i];
        int             keyGoal = g[i];
        bool            keyPrimary = _primary == i;
        for (j = i; j > 0 && selBegin(key) < selBegin(s[j - 1]); --j) {
            s[j] = s[j - 1];
            g[j] = g[j - 1];
            _primary = _primary == j - 1 ? j : _primary;
        }
        _primary = keyPrimary ? j : _primary;
        s[j] = key;
        g[j] = keyGoal;
    }
    for (i = 1, out = 0; i < n; ++i) {
        UITextSelection &last = s[out];
        bool             meet = selBegin(s[i]) < selEnd(last) || selBegin(s[i]) == selBegin(last);
        if (meet) {
            UITextPos a = selBegin(last), b = selEnd(s[i]) < selEnd(last) ? selEnd(last)
                                                                          : selEnd(s[i]);
            last = last.cursor < last.anchor ? makeSelection(b, a) : makeSelection(a, b);
        } else {
            s[++out] = s[i];
            g[out] = g[i];
        }
        _primary = _primary == i ? out : _primary;
    }
    _selections.count = _goals.count = (size_t)(n > 0 ? out + 1 : 0);
}

/* ---- Characters ---------------------------------------------------------- */

bool UITextEditor::isWordChar(uint32_t cp)
{
    return cp == '_' || (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') ||
           (cp >= 'A' && cp <= 'Z') || cp >= 0x80;
}

uint32_t UITextEditor::charAt(UITextPos pos) const
{
    CoreStr  line = _buffer.line(pos.line);
    uint32_t cp;

    if ((size_t)pos.column < line.len) {
        core_utf8_decode(line.ptr + pos.column, line.len - (size_t)pos.column, &cp);
        return cp;
    }
    return pos.line + 1 < _buffer.lineCount() ? '\n' : 0;
}

UITextPos UITextEditor::next(UITextPos pos) const
{
    CoreStr  line = _buffer.line(pos.line);
    uint32_t cp;

    if ((size_t)pos.column < line.len) {
        return uiTextPos(pos.line, pos.column + (int)core_utf8_decode(
                                                    line.ptr + pos.column,
                                                    line.len - (size_t)pos.column, &cp));
    }
    return pos.line + 1 < _buffer.lineCount() ? uiTextPos(pos.line + 1, 0) : pos;
}

UITextPos UITextEditor::prev(UITextPos pos) const
{
    CoreStr line = _buffer.line(pos.line);
    int     c = pos.column;

    if (c > 0) {
        do {
            --c;
        } while (c > 0 && ((unsigned char)line.ptr[c] & 0xC0) == 0x80);
        return uiTextPos(pos.line, c);
    }
    return pos.line > 0 ? uiTextPos(pos.line - 1, _buffer.lineLength(pos.line - 1)) : pos;
}

int UITextEditor::column(UITextPos pos) const
{
    return uiTextColumnOf(_buffer.line(pos.line), pos.column, _tabWidth);
}

UITextPos UITextEditor::atColumn(int line, int column) const
{
    return uiTextPos(line, uiTextByteOf(_buffer.line(line), column, _tabWidth));
}

/* ---- Moves --------------------------------------------------------------- */

UITextPos UITextEditor::wordBack(UITextPos from) const
{
    UITextPos p = from;
    while (p != uiTextPos(0, 0) && !isWordChar(charAt(prev(p)))) {
        p = prev(p);
    }
    while (p != uiTextPos(0, 0) && isWordChar(charAt(prev(p)))) {
        p = prev(p);
    }
    return p;
}

UITextPos UITextEditor::wordForward(UITextPos from) const
{
    UITextPos p = from, end = _buffer.end();
    while (p != end && isWordChar(charAt(p))) {
        p = next(p);
    }
    while (p != end && !isWordChar(charAt(p))) {
        p = next(p);
    }
    return p;
}

/* Home (IntelliJ's, VS Code's): the line's first character past its indent, and from there the
 * column 0 */
UITextPos UITextEditor::lineStart(UITextPos from) const
{
    CoreStr line = _buffer.line(from.line);
    int     indent = 0;
    while ((size_t)indent < line.len && (line.ptr[indent] == ' ' || line.ptr[indent] == '\t')) {
        ++indent;
    }
    return uiTextPos(from.line, from.column == indent ? 0 : indent);
}

UITextPos UITextEditor::lineEnd(UITextPos from) const
{
    return uiTextPos(from.line, _buffer.lineLength(from.line));
}

UITextPos UITextEditor::textStart(UITextPos from) const
{
    CORE_UNUSED(from);
    return uiTextPos(0, 0);
}

UITextPos UITextEditor::textEnd(UITextPos from) const
{
    CORE_UNUSED(from);
    return _buffer.end();
}

/* Where each move goes, in the order of Move. */
UITextPos (UITextEditor::*const UITextEditor::MOVES[MOVE_COUNT])(UITextPos) const = {
    &UITextEditor::prev,     &UITextEditor::next,    &UITextEditor::wordBack,
    &UITextEditor::wordForward, &UITextEditor::lineStart, &UITextEditor::lineEnd,
    &UITextEditor::textStart, &UITextEditor::textEnd,
};

UITextPos UITextEditor::target(UITextPos from, Move how) const
{
    return (this->*MOVES[how])(from);
}

void UITextEditor::move(Move how, bool extend)
{
    int i;

    for (i = 0; i < selectionCount(); ++i) {
        UITextSelection &s = at(i);
        bool collapse = !extend && s.anchor != s.cursor &&
                        (how == MOVE_CHAR_BACK || how == MOVE_CHAR_FORWARD);
        UITextPos to = collapse ? (how == MOVE_CHAR_BACK ? selBegin(s) : selEnd(s))
                                : shown(s.cursor, target(s.cursor, how));
        s = makeSelection(extend ? s.anchor : to, to);
    }
    clearGoals();
    normalize();
}

int UITextEditor::lineBy(int line, int lines) const
{
    int count = _buffer.lineCount(), row;
    if (_rows == NULL) {
        line += lines;
        return line < 0 ? -1 : line >= count ? count : line;
    }
    row = _rows->rowOfLine(line) + lines;
    if (row < 0) {
        return -1;
    }
    row = row < _rows->rowCount() ? _rows->ownRow(row, lines > 0) : row;   /* past inserted */
    return row >= _rows->rowCount() ? count : _rows->lineOfRow(row);
}

/* A move into hidden lines goes on past them: forward to the next shown line's start (past
 * inserted rows), back to the end of the shown line before them. */
UITextPos UITextEditor::shown(UITextPos from, UITextPos to) const
{
    int row, line;
    if (_rows == NULL) {
        return to;
    }
    row = _rows->rowOfLine(to.line);
    line = _rows->lineOfRow(row);
    if (line == to.line) {
        return to;
    }
    if (from < to && row + 1 < _rows->rowCount() &&
        (row = _rows->ownRow(row + 1, true)) < _rows->rowCount()) {
        return uiTextPos(_rows->lineOfRow(row), 0);
    }
    return uiTextPos(line, (int)_buffer.lineLength(line));
}

void UITextEditor::moveLines(int lines, bool extend)
{
    int count = _buffer.lineCount(), i;
    int last = _rows ? _rows->lineOfRow(_rows->rowCount() - 1) : count - 1;

    for (i = 0; i < selectionCount(); ++i) {
        UITextSelection &s = at(i);
        int              line = lineBy(s.cursor.line, lines);
        UITextPos        to;
        if (goal(i) < 0) {
            goal(i) = column(s.cursor);
        }
        /* Past the first or the last row, to the start or the end of its line. */
        to = line < 0       ? uiTextPos(0, 0)
           : line >= count  ? uiTextPos(last, (int)_buffer.lineLength(last))
                            : atColumn(line, goal(i));
        s = makeSelection(extend ? s.anchor : to, to);
    }
    normalize();
}

/* ---- Edits --------------------------------------------------------------- */

/* The same text for every range of the edit being made. */
void UITextEditor::sameText(const char *text, size_t length)
{
    int i;

    core_strbuf_clear(&_texts);
    core_strbuf_append(&_texts, text, length);
    core_array_clear(&_pieces);
    for (i = 0; i < selectionCount(); ++i) {
        Piece *p = (Piece *)core_array_push(&_pieces);
        p->at = 0;
        p->length = length;
    }
}

/* Starts the text of the next range (call once per range, then append
 * its text to _texts). */
void UITextEditor::nextPiece()
{
    Piece *p = (Piece *)core_array_push(&_pieces);
    p->at = _texts.len;
    p->length = 0;
}

void UITextEditor::endPiece()
{
    Piece *p = CORE_ARRAY_AT(&_pieces, Piece, _pieces.count - 1);
    p->length = _texts.len - p->at;
}

/* Ranges are in text order and do not overlap (each starts where the last
 * one ended at the earliest); range i gets piece i of _texts. Each edit moves the text after it: a
 * position on a later line moves by the lines the edit added, one on the
 * line where the edit ended moves by the columns it added there. */
/* How the edits made so far, in text order, move a later position: one
 * on a later line by the lines they added, one on the line where the last
 * edit ended by the columns it added there. */
struct UITextEditor::Shift {
    int lines;
    int line;      /* original line where the last edit ended (-1: none) */
    int columns;

    Shift() : lines(0), line(-1), columns(0) {}
    UITextPos map(UITextPos p) const
    {
        p.column += p.line == line ? columns : 0;
        p.line += lines;
        return p;
    }
    /* After the text up to `oldEnd` (original position) was replaced by
     * text that ends at `newEnd`. */
    void edited(UITextPos oldEnd, UITextPos newEnd)
    {
        lines = newEnd.line - oldEnd.line;
        columns = newEnd.column - oldEnd.column;
        line = oldEnd.line;
    }
};

void UITextEditor::replaceRanges(UITextHistory::Kind kind)
{
    const UITextSelection *r = CORE_ARRAY_DATA(&_ranges, UITextSelection);
    const Piece           *piece = CORE_ARRAY_DATA(&_pieces, Piece);
    Shift                  shift;
    int                    i;

    _history.beginGroup(kind, CORE_ARRAY_DATA(&_selections, UITextSelection), selectionCount());
    for (i = 0; i < selectionCount(); ++i) {
        UITextPos end = _history.replace(_buffer, shift.map(r[i].anchor), shift.map(r[i].cursor),
                                         _texts.data + piece[i].at, piece[i].length);
        at(i) = makeSelection(end, end);
        shift.edited(r[i].cursor, end);
    }
    normalize();
    clearGoals();
    _history.endGroup(CORE_ARRAY_DATA(&_selections, UITextSelection), selectionCount());
}

void UITextEditor::replaceEach(const UITextSelection *ranges, int count, const char *texts,
                               const size_t *offsets)
{
    CoreArray ends;   /* UITextPos: where each new text ends */
    Shift     shift;
    int       i, k;

    if (count <= 0) {
        return;
    }
    core_array_init(&ends, sizeof(UITextPos));
    _history.beginGroup(UITextHistory::OTHER, CORE_ARRAY_DATA(&_selections, UITextSelection),
                        selectionCount());
    for (i = 0; i < count; ++i) {
        UITextPos end = _history.replace(_buffer, shift.map(ranges[i].anchor),
                                         shift.map(ranges[i].cursor), texts + offsets[i],
                                         offsets[i + 1] - offsets[i]);
        core_array_append(&ends, &end);
        shift.edited(ranges[i].cursor, end);
    }
    /* Each end of every selection: moved by the edits before it, or to the
     * end of the new text of the range it was inside. */
    for (k = 0; k < selectionCount(); ++k) {
        UITextPos *sides[2];
        int        e;
        sides[0] = &at(k).anchor;
        sides[1] = &at(k).cursor;
        for (e = 0; e < 2; ++e) {
            UITextPos p = *sides[e], moved;
            Shift     upTo;
            for (i = 0; i < count && ranges[i].anchor < p; ++i) {
                if (p < ranges[i].cursor) {
                    break;
                }
                upTo.edited(ranges[i].cursor, *CORE_ARRAY_AT(&ends, UITextPos, (size_t)i));
            }
            moved = i < count && ranges[i].anchor < p && p < ranges[i].cursor
                        ? *CORE_ARRAY_AT(&ends, UITextPos, (size_t)i)
                        : upTo.map(p);
            *sides[e] = moved;
        }
    }
    normalize();
    clearGoals();
    _history.endGroup(CORE_ARRAY_DATA(&_selections, UITextSelection), selectionCount());
    core_array_fini(&ends);
}

/* The edit replaces the selections. */
void UITextEditor::selectionRanges()
{
    int i;

    core_array_clear(&_ranges);
    for (i = 0; i < selectionCount(); ++i) {
        UITextSelection *r = (UITextSelection *)core_array_push(&_ranges);
        *r = makeSelection(selBegin(selection(i)), selEnd(selection(i)));
    }
}

void UITextEditor::insert(const char *text, size_t length, UITextHistory::Kind kind)
{
    uint32_t first = 0;

    selectionRanges();
    if (kind == UITextHistory::TYPING && length > 0 && cursor() != uiTextPos(0, 0)) {
        /* A burst of typing ends with its word. */
        core_utf8_decode(text, length, &first);
        if (!isWordChar(first) && isWordChar(charAt(prev(cursor())))) {
            _history.breakMerge();
        }
    }
    sameText(text, length);
    replaceRanges(kind);
}

void UITextEditor::paste(const char *text, size_t length)
{
    size_t body = length > 0 && text[length - 1] == '\n' ? length - 1 : length;
    int    lines = 1;
    for (size_t k = 0; k < body; k++) {
        lines += text[k] == '\n';
    }
    if (selectionCount() < 2 || lines != selectionCount()) {
        insert(text, length, UITextHistory::OTHER);
        return;
    }
    selectionRanges();
    core_strbuf_clear(&_texts);
    core_strbuf_append(&_texts, text, body);
    core_array_clear(&_pieces);
    for (size_t start = 0, k = 0; k <= body; k++) {   /* a piece per line */
        if (k == body || text[k] == '\n') {
            Piece *p = (Piece *)core_array_push(&_pieces);
            p->at = start;
            p->length = k - start;
            start = k + 1;
        }
    }
    replaceRanges(UITextHistory::OTHER);
}

void UITextEditor::deleteTo(Move how)
{
    UITextPos prevEnd = uiTextPos(0, 0);
    bool      selected = hasSelectedText();
    bool      back = false;
    int       i;

    core_array_clear(&_ranges);
    for (i = 0; i < selectionCount(); ++i) {
        const UITextSelection &s = selection(i);
        UITextPos a = selBegin(s), b = selEnd(s);
        UITextSelection *r = (UITextSelection *)core_array_push(&_ranges);
        if (!selected) {
            UITextPos to = target(s.cursor, how);
            back = to < s.cursor;
            a = back ? to : s.cursor;
            b = back ? s.cursor : to;
        }
        /* Word deletions at two cursors may overlap: each takes what the
         * last one left. */
        a = a < prevEnd ? prevEnd : a;
        b = b < a ? a : b;
        *r = makeSelection(a, b);
        prevEnd = b;
    }
    sameText(0, 0);
    replaceRanges(selected ? UITextHistory::OTHER
                  : back   ? UITextHistory::DELETING_BACK
                           : UITextHistory::DELETING_FORWARD);
}

void UITextEditor::restore(const CoreArray &selections)
{
    size_t i;

    core_array_clear(&_selections);
    core_array_clear(&_goals);
    for (i = 0; i < selections.count; ++i) {
        const UITextSelection *s = CORE_ARRAY_AT(&selections, UITextSelection, i);
        addSelection(s->anchor, s->cursor);
    }
    if (_selections.count == 0) {
        select(uiTextPos(0, 0), uiTextPos(0, 0));
    }
}

bool UITextEditor::undo()
{
    if (!_history.undo(_buffer, &_undone)) {
        return false;
    }
    restore(_undone);
    return true;
}

bool UITextEditor::redo()
{
    if (!_history.redo(_buffer, &_undone)) {
        return false;
    }
    restore(_undone);
    return true;
}

void UITextEditor::appendSelectedText(CoreStrBuf *out) const
{
    for (int i = 0; i < selectionCount(); ++i) {
        const UITextSelection &s = selection(i);
        if (i > 0) {
            core_strbuf_append_char(out, '\n');
        }
        if (s.anchor != s.cursor) {
            _buffer.appendText(out, selBegin(s), selEnd(s));
        } else if (selectionCount() > 1) {   /* a cursor alone among several: its line */
            CoreStr line = _buffer.line(s.cursor.line);
            core_strbuf_append(out, line.ptr, line.len);
        }
    }
}

/* ---- Lines --------------------------------------------------------------- */

void UITextEditor::newLine(bool autoIndent)
{
    int i;

    selectionRanges();
    core_strbuf_clear(&_texts);
    core_array_clear(&_pieces);
    for (i = 0; i < selectionCount(); ++i) {
        UITextPos at = selBegin(selection(i));
        CoreStr   line = _buffer.line(at.line);
        int       n = 0;
        while (autoIndent && n < at.column && (line.ptr[n] == ' ' || line.ptr[n] == '\t')) {
            ++n;
        }
        nextPiece();
        core_strbuf_append_char(&_texts, '\n');
        core_strbuf_append(&_texts, line.ptr, (size_t)n);
        endPiece();
    }
    replaceRanges(UITextHistory::OTHER);
}

void UITextEditor::collectLines()
{
    int i;

    core_array_clear(&_lines);
    for (i = 0; i < selectionCount(); ++i) {
        UITextPos a = selBegin(selection(i)), b = selEnd(selection(i));
        int       last = b.line > a.line && b.column == 0 ? b.line - 1 : b.line, line;
        for (line = a.line; line <= last; ++line) {
            const LineEdit *prev = _lines.count
                                       ? CORE_ARRAY_AT(&_lines, LineEdit, _lines.count - 1)
                                       : 0;
            if (!prev || prev->line < line) {
                LineEdit *e = (LineEdit *)core_array_push(&_lines);
                e->line = line;
                e->removed = 0;
                e->added = 0;
                e->at = 0;
            }
        }
    }
}

/* Where `pos` is after the edits of _lines: a column after the old
 * indentation moves with the text (one at the line's start stays there);
 * one inside it stays, within the new indentation. */
UITextPos UITextEditor::shifted(UITextPos pos) const
{
    const LineEdit *e = CORE_ARRAY_DATA(&_lines, LineEdit);
    int             lo = 0, hi = (int)_lines.count - 1;

    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (e[mid].line == pos.line) {
            if (pos.column > 0 && pos.column >= e[mid].removed) {
                pos.column += e[mid].added - e[mid].removed;
            } else {
                pos.column = CORE_MIN(pos.column, e[mid].added);
            }
            return pos;
        }
        if (e[mid].line < pos.line) {
            lo = mid + 1;
        } else {
            hi = mid - 1;
        }
    }
    return pos;
}

void UITextEditor::editLineStarts()
{
    const LineEdit *e = CORE_ARRAY_DATA(&_lines, LineEdit);
    size_t          i;
    int             k;

    _history.beginGroup(UITextHistory::OTHER, CORE_ARRAY_DATA(&_selections, UITextSelection),
                        selectionCount());
    for (i = 0; i < _lines.count; ++i) {
        if (e[i].removed > 0 || e[i].added > 0) {
            _history.replace(_buffer, uiTextPos(e[i].line, 0), uiTextPos(e[i].line, e[i].removed),
                             _texts.data + e[i].at, (size_t)e[i].added);
        }
    }
    for (k = 0; k < selectionCount(); ++k) {
        at(k) = makeSelection(shifted(at(k).anchor), shifted(at(k).cursor));
    }
    normalize();
    clearGoals();
    _history.endGroup(CORE_ARRAY_DATA(&_selections, UITextSelection), selectionCount());
}

/* The blanks a line starts with: their bytes, and their display columns in `columns`. */
static int leadingBlanks(CoreStr line, int tabWidth, int *columns)
{
    int n = 0, c = 0;
    while ((size_t)n < line.len && (line.ptr[n] == ' ' || line.ptr[n] == '\t')) {
        c = line.ptr[n] == '\t' ? (c / tabWidth + 1) * tabWidth : c + 1;
        ++n;
    }
    *columns = c;
    return n;
}

void UITextEditor::appendBlanks(CoreStrBuf *out, int from, int to, bool useTabs) const
{
    int tab = CORE_MAX(_tabWidth, 1);
    while (useTabs && (from / tab + 1) * tab <= to) {
        core_strbuf_append_char(out, '\t');
        from = (from / tab + 1) * tab;
    }
    for (; from < to; ++from) {
        core_strbuf_append_char(out, ' ');
    }
}

void UITextEditor::reindentLines(int levels, bool useTabs)
{
    int    unit = CORE_MAX(_indentWidth, 1);
    size_t k;

    collectLines();
    core_strbuf_clear(&_texts);
    for (k = 0; k < _lines.count; ++k) {
        LineEdit *e = CORE_ARRAY_AT(&_lines, LineEdit, k);
        int       columns, to;
        e->removed = leadingBlanks(_buffer.line(e->line), CORE_MAX(_tabWidth, 1), &columns);
        if (levels < 0 && columns == 0) {
            continue;   /* nothing to take away */
        }
        /* to the next or the previous level (a column of a multiple of the unit) */
        to = levels > 0 ? (columns / unit + levels) * unit
                        : CORE_MAX(((columns - 1) / unit + 1 + levels) * unit, 0);
        e->at = _texts.len;
        appendBlanks(&_texts, 0, to, useTabs);
        e->added = (int)(_texts.len - e->at);
    }
    editLineStarts();
}

void UITextEditor::indent(bool useTabs)
{
    int  unit = CORE_MAX(_indentWidth, 1), i;
    bool lines = false;

    for (i = 0; i < selectionCount(); ++i) {
        lines = lines || selBegin(selection(i)).line != selEnd(selection(i)).line;
    }
    if (lines) {
        reindentLines(1, useTabs);
        return;
    }
    /* At each cursor, to the next level. */
    selectionRanges();
    core_strbuf_clear(&_texts);
    core_array_clear(&_pieces);
    for (i = 0; i < selectionCount(); ++i) {
        int from = column(selBegin(selection(i)));
        nextPiece();
        appendBlanks(&_texts, from, (from / unit + 1) * unit, useTabs);
        endPiece();
    }
    replaceRanges(UITextHistory::OTHER);
}

void UITextEditor::outdent(bool useTabs)
{
    reindentLines(-1, useTabs);
}

/* ---- Line commands --------------------------------------------------------------- */

void UITextEditor::lineBlocks(CoreArray *out)
{
    size_t k;
    collectLines();
    core_array_clear(out);
    for (k = 0; k < _lines.count; ++k) {
        int line = CORE_ARRAY_AT(&_lines, LineEdit, k)->line;
        if (out->count > 0 && CORE_ARRAY_AT(out, int, out->count - 1)[0] == line - 1) {
            CORE_ARRAY_AT(out, int, out->count - 1)[0] = line;   /* the run goes on */
        } else {
            core_array_append(out, &line);   /* first */
            core_array_append(out, &line);   /* last */
        }
    }
}

void UITextEditor::appendLines(int first, int last, CoreStrBuf *out) const
{
    int line;
    for (line = first; line <= last; ++line) {
        CoreStr text = _buffer.line(line);
        if (line > first) {
            core_strbuf_append_char(out, '\n');
        }
        core_strbuf_append(out, text.ptr, text.len);
    }
}

void UITextEditor::replaceKeeping(const CoreArray &ranges, const CoreStrBuf &texts,
                                  const CoreArray &offsets, const CoreArray &selections,
                                  int lines)
{
    size_t i;
    replaceEach(CORE_ARRAY_DATA(&ranges, UITextSelection), (int)ranges.count,
                texts.data ? texts.data : "", CORE_ARRAY_DATA(&offsets, size_t));
    core_array_clear(&_selections);
    core_array_clear(&_goals);
    for (i = 0; i < selections.count; ++i) {
        UITextSelection s = *CORE_ARRAY_AT(&selections, UITextSelection, i);
        s.anchor.line += lines;
        s.cursor.line += lines;
        addSelection(s.anchor, s.cursor);   /* clamped */
    }
}

/* A range from `a` to `b` and its text (the text appended to `texts` by the caller first). */
static void addRange(CoreArray *ranges, CoreArray *offsets, const CoreStrBuf &texts,
                     UITextPos a, UITextPos b)
{
    UITextSelection r;
    size_t          end = texts.len;
    r.anchor = a;
    r.cursor = b;
    core_array_append(ranges, &r);
    core_array_append(offsets, &end);
}

void UITextEditor::deleteLines()
{
    CoreArray  blocks, ranges, offsets, kept;
    CoreStrBuf none;
    int        last = _buffer.lineCount() - 1, i;
    size_t     k, zero = 0;

    core_array_init(&blocks, sizeof(int));
    core_array_init(&ranges, sizeof(UITextSelection));
    core_array_init(&offsets, sizeof(size_t));
    core_array_init(&kept, sizeof(UITextSelection));
    core_strbuf_init(&none);
    lineBlocks(&blocks);
    core_array_append(&offsets, &zero);
    for (k = 0; k < blocks.count; k += 2) {
        int a = *CORE_ARRAY_AT(&blocks, int, k), b = *CORE_ARRAY_AT(&blocks, int, k + 1);
        if (b < last) {
            addRange(&ranges, &offsets, none, uiTextPos(a, 0), uiTextPos(b + 1, 0));
        } else if (a > 0) {   /* the last lines: the break before them goes */
            addRange(&ranges, &offsets, none, uiTextPos(a - 1, _buffer.lineLength(a - 1)),
                     uiTextPos(b, _buffer.lineLength(b)));
        } else {
            addRange(&ranges, &offsets, none, uiTextPos(0, 0),
                     uiTextPos(b, _buffer.lineLength(b)));
        }
    }
    /* each cursor at its column on the line that comes up where its block was (lines
     * removed above it move it up; the last line at most) */
    for (k = 0; k < blocks.count; k += 2) {
        last -= *CORE_ARRAY_AT(&blocks, int, k + 1) - *CORE_ARRAY_AT(&blocks, int, k) + 1;
    }
    for (i = 0; i < selectionCount(); ++i) {
        UITextSelection s = selection(i);
        int             line = s.cursor.line, up = 0;
        for (k = 0; k < blocks.count; k += 2) {
            int a = *CORE_ARRAY_AT(&blocks, int, k), b = *CORE_ARRAY_AT(&blocks, int, k + 1);
            if (b < s.cursor.line) {
                up += b - a + 1;
            } else if (a <= s.cursor.line) {
                line = a;   /* inside: where the block was */
            }
        }
        s.cursor = uiTextPos(CORE_MAX(CORE_MIN(line - up, last), 0), s.cursor.column);
        s.anchor = s.cursor;
        core_array_append(&kept, &s);
    }
    replaceKeeping(ranges, none, offsets, kept, 0);
    core_strbuf_fini(&none);
    core_array_fini(&kept);
    core_array_fini(&offsets);
    core_array_fini(&ranges);
    core_array_fini(&blocks);
}

void UITextEditor::duplicate()
{
    CoreArray  ranges, offsets, kept;
    CoreStrBuf texts;
    int        i, below = 0;
    size_t     zero = 0;
    bool       lines = !hasSelectedText();

    core_array_init(&ranges, sizeof(UITextSelection));
    core_array_init(&offsets, sizeof(size_t));
    core_array_init(&kept, sizeof(UITextSelection));
    core_strbuf_init(&texts);
    core_array_append(&offsets, &zero);
    for (i = 0; i < selectionCount(); ++i) {
        UITextSelection s = selection(i);
        UITextPos       end = selEnd(s);
        if (lines) {   /* the line again, after its break */
            UITextPos at = uiTextPos(s.cursor.line, _buffer.lineLength(s.cursor.line));
            if (i > 0 && selection(i - 1).cursor.line == s.cursor.line) {
                continue;   /* two cursors on one line: one copy */
            }
            core_strbuf_append_char(&texts, '\n');
            appendLines(s.cursor.line, s.cursor.line, &texts);
            addRange(&ranges, &offsets, texts, at, at);
            below++;
            s.anchor.line += below;
            s.cursor.line += below;
        } else {
            _buffer.appendText(&texts, selBegin(s), end);
            addRange(&ranges, &offsets, texts, end, end);
        }
        core_array_append(&kept, &s);
    }
    replaceKeeping(ranges, texts, offsets, kept, 0);
    core_strbuf_fini(&texts);
    core_array_fini(&kept);
    core_array_fini(&offsets);
    core_array_fini(&ranges);
}

bool UITextEditor::moveLinesBy(int direction)
{
    CoreArray  blocks, ranges, offsets, kept;
    CoreStrBuf texts;
    size_t     k, zero = 0;
    int        i, last = _buffer.lineCount() - 1;
    bool       ok = true;

    core_array_init(&blocks, sizeof(int));
    lineBlocks(&blocks);
    for (k = 0; k < blocks.count && ok; k += 2) {
        int a = *CORE_ARRAY_AT(&blocks, int, k), b = *CORE_ARRAY_AT(&blocks, int, k + 1);
        ok = direction < 0 ? a > 0 : b < last;
    }
    if (!ok || blocks.count == 0) {
        core_array_fini(&blocks);
        return false;
    }
    core_array_init(&ranges, sizeof(UITextSelection));
    core_array_init(&offsets, sizeof(size_t));
    core_array_init(&kept, sizeof(UITextSelection));
    core_strbuf_init(&texts);
    core_array_append(&offsets, &zero);
    for (k = 0; k < blocks.count; k += 2) {
        int a = *CORE_ARRAY_AT(&blocks, int, k), b = *CORE_ARRAY_AT(&blocks, int, k + 1);
        int from = direction < 0 ? a - 1 : a, to = direction < 0 ? b : b + 1;
        if (direction < 0) {   /* the block, then the line that was above it */
            appendLines(a, b, &texts);
            core_strbuf_append_char(&texts, '\n');
            appendLines(a - 1, a - 1, &texts);
        } else {               /* the line that was below it, then the block */
            appendLines(b + 1, b + 1, &texts);
            core_strbuf_append_char(&texts, '\n');
            appendLines(a, b, &texts);
        }
        addRange(&ranges, &offsets, texts, uiTextPos(from, 0),
                 uiTextPos(to, _buffer.lineLength(to)));
    }
    for (i = 0; i < selectionCount(); ++i) {
        core_array_append(&kept, &selection(i));
    }
    replaceKeeping(ranges, texts, offsets, kept, direction < 0 ? -1 : 1);
    core_strbuf_fini(&texts);
    core_array_fini(&kept);
    core_array_fini(&offsets);
    core_array_fini(&ranges);
    core_array_fini(&blocks);
    return true;
}

/* ---- Carets ------------------------------------------------------------------------ */

bool UITextEditor::addCaretsBy(int direction)
{
    CoreArray added;
    int       i, n = selectionCount();
    core_array_init(&added, sizeof(UITextPos));
    for (i = 0; i < n; ++i) {
        UITextPos c = selection(i).cursor;
        int       line = lineBy(c.line, direction < 0 ? -1 : 1);
        int       column = goal(i) >= 0 ? goal(i) : this->column(c);
        if (line >= 0 && line < _buffer.lineCount()) {
            UITextPos p = atColumn(line, column);
            core_array_append(&added, &p);
        }
    }
    for (i = 0; i < (int)added.count; ++i) {
        UITextPos p = *CORE_ARRAY_AT(&added, UITextPos, i);
        addSelection(p, p);
    }
    i = (int)added.count;
    core_array_fini(&added);
    return i > 0;
}

/* The text of the primary selection into `out`; without one, the word at the cursor is
 * selected first. False when there is no text. */
static bool occurrenceText(UITextEditor &e, CoreStrBuf *out)
{
    const UITextSelection &p = e.primary();
    core_strbuf_clear(out);
    if (p.anchor == p.cursor) {
        e.selectWord(p.cursor);
    }
    e.buffer().appendText(out, selBegin(e.primary()), selEnd(e.primary()));
    return out->len > 0 && memchr(out->data, '\n', out->len) == NULL;
}

bool UITextEditor::addNextOccurrence()
{
    CoreStrBuf          text;
    UITextSearch        search;
    UITextSearchOptions options = { true, false, false };
    UITextSelection     match;
    bool                found = false;
    int                 i;

    core_strbuf_init(&text);
    if (!hasSelectedText()) {
        occurrenceText(*this, &text);   /* the word: the first selection */
        found = hasSelectedText();
    } else if (occurrenceText(*this, &text) &&
               search.setPattern(text.data, text.len, options, NULL) &&
               search.findNext(_buffer, selEnd(selection(selectionCount() - 1)), true,
                               &match)) {
        for (i = 0; i < selectionCount() && !found; ++i) {
            found = selection(i).anchor == match.anchor || selection(i).cursor == match.anchor;
        }
        found = !found;   /* every one selected already: none more */
        if (found) {
            addSelection(match.anchor, match.cursor);
        }
    }
    core_strbuf_fini(&text);
    return found;
}

void UITextEditor::selectAllOccurrences()
{
    CoreStrBuf          text;
    UITextSearch        search;
    UITextSearchOptions options = { true, false, false };
    UITextSelection     match;
    UITextPos           from = uiTextPos(0, 0);

    core_strbuf_init(&text);
    if (occurrenceText(*this, &text) && search.setPattern(text.data, text.len, options, NULL)) {
        UITextSelection keep = primary();
        core_array_clear(&_selections);
        core_array_clear(&_goals);
        while (search.findNext(_buffer, from, false, &match)) {
            if (!(match.anchor == keep.anchor || match.anchor == selBegin(keep))) {
                addSelection(match.anchor, match.cursor);
            }
            from = match.cursor;
        }
        addSelection(keep.anchor, keep.cursor);   /* the primary stays the one it was */
    }
    core_strbuf_fini(&text);
}

void UITextEditor::toggleCaret(UITextPos at)
{
    int i;
    at = _buffer.clamp(at);
    for (i = 0; i < selectionCount() && selectionCount() > 1; ++i) {
        if (selection(i).anchor == at && selection(i).cursor == at) {
            core_array_remove(&_selections, (size_t)i);
            core_array_remove(&_goals, (size_t)i);
            _primary = CORE_MIN(_primary, selectionCount() - 1);
            return;
        }
    }
    addSelection(at, at);
}

bool UITextEditor::keepPrimary()
{
    UITextSelection p;
    if (selectionCount() <= 1) {
        return false;
    }
    p = primary();
    select(p.anchor, p.cursor);
    return true;
}
