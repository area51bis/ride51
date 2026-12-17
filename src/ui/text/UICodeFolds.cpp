/*
 * ui/text/UICodeFolds.cpp - Code folding (see the header).
 */
#include "ui/text/UICodeFolds.h"

#include <string.h>

UITextRows::~UITextRows()
{
}

bool UITextRows::insertedText(int row, CoreStr *text) const
{
    CORE_UNUSED(row);
    CORE_UNUSED(text);
    return false;
}

int UITextRows::ownRow(int row, bool after) const
{
    CORE_UNUSED(after);
    return row;
}

UITextFolder::~UITextFolder()
{
}

/* Elements [at, at + removed) of `a` replaced with `count` of `items` (NULL: left for the
 * caller to fill). */
static void splice(CoreArray *a, size_t at, size_t removed, const void *items, size_t count)
{
    size_t old = a->count, size = a->elem_size;
    char  *d;
    if (count > removed) {
        core_array_resize(a, old + count - removed);
    }
    d = (char *)a->data;
    memmove(d + (at + count) * size, d + (at + removed) * size, (old - at - removed) * size);
    if (items != NULL && count > 0) {
        memcpy(d + at * size, items, count * size);
    }
    a->count = old + count - removed;
}

UICodeFolds::UICodeFolds()
    : _lexer(NULL), _folder(NULL), _staleFrom(0), _staleTo(0), _moved(false), _unfolded(false)
{
    core_array_init(&_lines, sizeof(Line));
    core_array_init(&_marks, sizeof(Mark));
    core_array_init(&_regions, sizeof(UIFoldRegion));
    core_array_init(&_collapsed, sizeof(int));
    core_array_init(&_hidden, sizeof(Hidden));
    core_array_init(&_tokens, sizeof(UIToken));
    core_array_init(&_found, sizeof(UIFoldMark));
    core_array_init(&_fresh, sizeof(Mark));
}

UICodeFolds::~UICodeFolds()
{
    core_array_fini(&_lines);
    core_array_fini(&_marks);
    core_array_fini(&_regions);
    core_array_fini(&_collapsed);
    core_array_fini(&_hidden);
    core_array_fini(&_tokens);
    core_array_fini(&_found);
    core_array_fini(&_fresh);
}

void UICodeFolds::setLanguage(const UITextLexer *lexer, const UITextFolder *folder,
                              const UITextBuffer &buffer)
{
    int   n = buffer.lineCount(), i;
    Line *lines;
    _lexer = lexer;
    _folder = folder;
    core_array_resize(&_lines, (size_t)n);
    lines = CORE_ARRAY_DATA(&_lines, Line);
    for (i = 0; i < n; i++) {
        lines[i].state = -1;
        lines[i].marks = 0;
    }
    lines[0].state = 0;
    core_array_clear(&_marks);
    core_array_clear(&_regions);
    core_array_clear(&_collapsed);
    core_array_clear(&_hidden);
    _staleFrom = 0;
    _staleTo = n;
    _moved = true;
}

int UICodeFolds::marksBefore(int line) const
{
    const Line *lines = CORE_ARRAY_DATA(&_lines, Line);
    int         n = 0, i;
    for (i = 0; i < line; i++) {
        n += lines[i].marks;
    }
    return n;
}

/* Lines s..s+removed become s..s+added: their marks go, the lines after keep theirs; the
 * hidden runs after them move, one they touch unfolds (its lines were edited). */
void UICodeFolds::update(const UITextChange &change)
{
    int     s = change.start.line, removed = change.oldEnd.line - s;
    int     added = change.newEnd.line - s, delta = added - removed, to = s + added + 1, i;
    Line   *lines;
    size_t  k, kept;

    /* One line edited keeps its marks until it is lexed again, to tell whether they changed;
     * lines that come or go take theirs away, and the marks are paired again. */
    if (removed > 0 || added > 0) {
        int  first = marksBefore(s), dropped = marksBefore(s + removed + 1) - first;
        Line stale = { -1, 0 };
        splice(&_marks, (size_t)first, (size_t)dropped, NULL, 0);
        lines = CORE_ARRAY_DATA(&_lines, Line);
        stale.state = lines[s].state;   /* the lines before it are as they were */
        splice(&_lines, (size_t)s, (size_t)removed + 1, NULL, (size_t)added + 1);
        lines = CORE_ARRAY_DATA(&_lines, Line);
        for (i = 1; i <= added; i++) {
            lines[s + i].state = -1;
            lines[s + i].marks = 0;
        }
        lines[s] = stale;
        _moved = true;
    }

    for (k = 0, kept = 0; k < _hidden.count; k++) {
        Hidden h = *CORE_ARRAY_AT(&_hidden, Hidden, k);
        if (h.first > s + removed) {
            h.first += delta;
            h.last += delta;
        } else if (h.last >= s) {   /* edited: its regions unfold */
            size_t c, left = 0;
            _unfolded = true;
            for (c = 0; c < _collapsed.count; c++) {
                int f = *CORE_ARRAY_AT(&_collapsed, int, c);
                if (f < h.first - 1 || f > h.last) {
                    *CORE_ARRAY_AT(&_collapsed, int, left++) = f;
                }
            }
            _collapsed.count = left;
            continue;
        }
        *CORE_ARRAY_AT(&_hidden, Hidden, kept++) = h;
    }
    _hidden.count = kept;
    for (k = 0, kept = 0; k < _collapsed.count; k++) {
        int f = *CORE_ARRAY_AT(&_collapsed, int, k);
        if (f > s && f <= s + removed) {
            continue;   /* its line went */
        }
        *CORE_ARRAY_AT(&_collapsed, int, kept++) = f > s + removed ? f + delta : f;
    }
    _collapsed.count = kept;
    for (k = 0, i = 0; k < _hidden.count; k++) {
        Hidden *h = CORE_ARRAY_AT(&_hidden, Hidden, k);
        h->before = i;
        i += h->last - h->first + 1;
    }

    if (_staleFrom < _staleTo) {
        if (_staleTo > s + removed + 1) {
            to = CORE_MAX(to, _staleTo + delta);
        }
        _staleFrom = CORE_MIN(_staleFrom, s);
    } else {
        _staleFrom = s;
    }
    _staleTo = to;
}

bool UICodeFolds::refresh(const UITextBuffer &buffer)
{
    if (!enabled() || _staleFrom >= _staleTo) {
        return false;
    }
    CORE_ASSERT((int)_lines.count == buffer.lineCount());
    if (relex(buffer) || _moved) {
        pair();
        fold();
    } else if (_unfolded) {
        fold();
    }
    _moved = _unfolded = false;
    _staleFrom = _staleTo = 0;
    return true;
}

/* Whether the text of `line` before byte `column` is blank. */
static bool startsLine(CoreStr line, int column)
{
    int i;
    for (i = 0; i < column && i < (int)line.len; i++) {
        if (line.ptr[i] != ' ' && line.ptr[i] != '\t') {
            return false;
        }
    }
    return true;
}

/* From the first stale line, each line's marks again, until a line past the stale ones
 * starts in the state it had: the marks of the lines after it are as they were. */
bool UICodeFolds::relex(const UITextBuffer &buffer)
{
    Line  *lines = CORE_ARRAY_DATA(&_lines, Line);
    int    n = (int)_lines.count, line = _staleFrom;
    int    state = line == 0 ? 0 : lines[line].state;
    size_t first = (size_t)marksBefore(line), end = first, k;
    bool   changed = false;   /* a line has other marks: compared below, or another count */

    CORE_ASSERT(state >= 0);
    core_array_clear(&_fresh);
    for (; line < n; line++) {
        Line   *l = &lines[line];
        CoreStr text = buffer.line(line);
        int     next;
        if (line >= _staleTo && l->state == state) {
            break;
        }
        end += (size_t)l->marks;
        l->state = state;
        core_array_clear(&_tokens);
        core_array_clear(&_found);
        next = _lexer->lexLine(text, state, &_tokens);
        _folder->foldMarks(text, state, next, CORE_ARRAY_DATA(&_tokens, UIToken),
                           (int)_tokens.count, &_found);
        for (k = 0; k < _found.count; k++) {
            const UIFoldMark *f = CORE_ARRAY_AT(&_found, UIFoldMark, k);
            Mark             *m = (Mark *)core_array_push(&_fresh);
            m->kind = f->kind;
            m->open = f->open;
            m->startsLine = !f->open && startsLine(text, f->column);
        }
        changed = changed || l->marks != (int)_found.count;
        l->marks = (int)_found.count;
        state = next;
    }
    for (k = 0; k < _fresh.count && !changed; k++) {
        const Mark *a = CORE_ARRAY_AT(&_fresh, Mark, k);
        const Mark *b = CORE_ARRAY_AT(&_marks, Mark, first + k);
        changed = a->kind != b->kind || a->open != b->open || a->startsLine != b->startsLine;
    }
    splice(&_marks, first, end - first, _fresh.data, _fresh.count);
    return changed;
}

struct OpenMark {
    int line;
    int kind;
    int region;   /* its place in _regions */
};

/* The marks in pairs: each closing with the last opening of its kind still open (those opened
 * after it go). Each opening takes its place in _regions as it comes, so they are in order of
 * first line, the widest first; those that make no region are taken out after. Then the
 * folded regions again, by their first lines. */
void UICodeFolds::pair()
{
    const Line   *lines = CORE_ARRAY_DATA(&_lines, Line);
    const Mark   *m = CORE_ARRAY_DATA(&_marks, Mark);
    CoreArray     open;
    UIFoldRegion *r;
    int           line, k, j;
    size_t        c, kept;

    core_array_init(&open, sizeof(OpenMark));
    core_array_clear(&_regions);
    for (line = 0; line < (int)_lines.count; line++) {
        for (k = 0; k < lines[line].marks; k++, m++) {
            OpenMark *o = CORE_ARRAY_DATA(&open, OpenMark);
            if (m->open) {
                OpenMark mark = { line, m->kind, (int)_regions.count };
                r = (UIFoldRegion *)core_array_push(&_regions);
                r->first = line;
                r->last = -1;   /* none yet */
                r->close = -1;
                r->collapsed = false;
                core_array_append(&open, &mark);
                continue;
            }
            for (j = (int)open.count - 1; j >= 0 && o[j].kind != m->kind; j--) {
            }
            if (j >= 0) {
                r = CORE_ARRAY_AT(&_regions, UIFoldRegion, o[j].region);
                r->close = line;
                r->last = m->startsLine ? line - 1 : line;
                open.count = (size_t)j;
            }
        }
    }
    core_array_fini(&open);
    r = CORE_ARRAY_DATA(&_regions, UIFoldRegion);
    for (c = 0, kept = 0; c < _regions.count; c++) {
        if (r[c].last > r[c].first) {
            r[kept++] = r[c];
        }
    }
    _regions.count = kept;
}

/* The regions whose first lines _collapsed has are folded, the others not (those lines may
 * have moved, or unfolded, since). */
void UICodeFolds::fold()
{
    UIFoldRegion *r = CORE_ARRAY_DATA(&_regions, UIFoldRegion);
    size_t        c;
    for (c = 0; c < _regions.count; c++) {
        r[c].collapsed = false;
    }
    for (c = 0; c < _collapsed.count; c++) {
        int i = at(*CORE_ARRAY_AT(&_collapsed, int, c));
        if (i >= 0) {
            r[i].collapsed = true;
        }
    }
    hide();
}

const UIFoldRegion &UICodeFolds::region(int index) const
{
    return *CORE_ARRAY_AT(&_regions, UIFoldRegion, index);
}

int UICodeFolds::at(int line) const
{
    const UIFoldRegion *r = CORE_ARRAY_DATA(&_regions, UIFoldRegion);
    int                 lo = 0, hi = (int)_regions.count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (r[mid].first < line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < (int)_regions.count && r[lo].first == line ? lo : -1;
}

int UICodeFolds::around(int line) const
{
    const UIFoldRegion *r = CORE_ARRAY_DATA(&_regions, UIFoldRegion);
    int                 i, best = -1;
    for (i = 0; i < (int)_regions.count && r[i].first <= line; i++) {
        if (line <= r[i].close && !r[i].collapsed) {
            best = i;
        }
    }
    return best;
}

/* The folded regions' first lines and their hidden runs again. */
void UICodeFolds::hide()
{
    const UIFoldRegion *r = CORE_ARRAY_DATA(&_regions, UIFoldRegion);
    size_t              i;
    int                 before = 0;

    core_array_clear(&_collapsed);
    core_array_clear(&_hidden);
    for (i = 0; i < _regions.count; i++) {
        Hidden *last = _hidden.count ? CORE_ARRAY_AT(&_hidden, Hidden, _hidden.count - 1) : NULL;
        if (!r[i].collapsed) {
            continue;
        }
        core_array_append(&_collapsed, &r[i].first);
        if (last && r[i].first <= last->last) {   /* inside a folded one */
            last->last = CORE_MAX(last->last, r[i].last);
        } else {
            Hidden h = { r[i].first + 1, r[i].last, 0 };
            core_array_append(&_hidden, &h);
        }
    }
    for (i = 0; i < _hidden.count; i++) {
        Hidden *h = CORE_ARRAY_AT(&_hidden, Hidden, i);
        h->before = before;
        before += h->last - h->first + 1;
    }
}

void UICodeFolds::setCollapsed(int index, bool collapsed)
{
    CORE_ARRAY_AT(&_regions, UIFoldRegion, index)->collapsed = collapsed;
    hide();
}

void UICodeFolds::setAll(bool collapsed)
{
    size_t i;
    for (i = 0; i < _regions.count; i++) {
        CORE_ARRAY_AT(&_regions, UIFoldRegion, i)->collapsed = collapsed;
    }
    hide();
}

bool UICodeFolds::show(int line)
{
    size_t i;
    bool   shown = false;
    if (!hidden(line)) {
        return false;
    }
    for (i = 0; i < _regions.count; i++) {
        UIFoldRegion *r = CORE_ARRAY_AT(&_regions, UIFoldRegion, i);
        if (r->collapsed && r->first < line && line <= r->last) {
            r->collapsed = false;
            shown = true;
        }
    }
    hide();
    return shown;
}

int UICodeFolds::runAt(int line) const
{
    const Hidden *h = CORE_ARRAY_DATA(&_hidden, Hidden);
    int           lo = 0, hi = (int)_hidden.count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (h[mid].first <= line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo - 1;
}

bool UICodeFolds::hidden(int line) const
{
    int r = runAt(line);
    return r >= 0 && line <= CORE_ARRAY_AT(&_hidden, Hidden, r)->last;
}

int UICodeFolds::rowEnd(int line) const
{
    int r = runAt(line + 1);
    if (r >= 0 && line + 1 <= CORE_ARRAY_AT(&_hidden, Hidden, r)->last) {
        return CORE_ARRAY_AT(&_hidden, Hidden, r)->last;
    }
    return line;
}

int UICodeFolds::rowCount() const
{
    const Hidden *h = _hidden.count ? CORE_ARRAY_AT(&_hidden, Hidden, _hidden.count - 1) : NULL;
    return (int)_lines.count - (h ? h->before + h->last - h->first + 1 : 0);
}

int UICodeFolds::rowOfLine(int line) const
{
    int           r = runAt(line);
    const Hidden *h;
    if (r < 0) {
        return line;
    }
    h = CORE_ARRAY_AT(&_hidden, Hidden, r);
    return line <= h->last ? h->first - 1 - h->before : line - h->before - (h->last - h->first + 1);
}

/* The last run whose first line's row is before `row`: the row's line is past it. */
int UICodeFolds::lineOfRow(int row) const
{
    const Hidden *h = CORE_ARRAY_DATA(&_hidden, Hidden);
    int           lo = 0, hi = (int)_hidden.count;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (h[mid].first - 1 - h[mid].before < row) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo == 0 ? row : row + h[lo - 1].before + h[lo - 1].last - h[lo - 1].first + 1;
}
