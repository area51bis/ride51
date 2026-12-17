/*
 * ui/text/UITextInserts.cpp - Lines shown after a line, not the text's (D-121).
 */
#include "ui/text/UITextInserts.h"

#include "core/alloc.h"
#include "ui/text/UITextColumns.h"

#include <string.h>

UITextInserts::UITextInserts(const UITextRows &rows) : _rows(rows), _widest(-1), _widestTab(0)
{
    core_array_init(&_inserts, sizeof(Insert));
    core_array_init(&_tokens, sizeof(UIToken));
}

UITextInserts::~UITextInserts()
{
    clear();
    core_array_fini(&_inserts);
    core_array_fini(&_tokens);
}

void UITextInserts::drop(Insert *insert)
{
    core_free(insert->text);
    core_array_fini(&insert->starts);
    core_array_fini(&insert->states);
}

void UITextInserts::clear()
{
    for (size_t i = 0; i < _inserts.count; i++) {
        drop(CORE_ARRAY_AT(&_inserts, Insert, i));
    }
    core_array_clear(&_inserts);
    _widest = -1;
}

int UITextInserts::find(int line) const
{
    for (size_t i = 0; i < _inserts.count; i++) {
        if (CORE_ARRAY_AT(&_inserts, Insert, i)->line == line) {
            return (int)i;
        }
    }
    return -1;
}

int UITextInserts::lineAt(int i) const
{
    return CORE_ARRAY_AT(&_inserts, Insert, (size_t)i)->line;
}

/* Line `i` (from 0) of a text of `lines` lines starting at `starts`, without its break. */
static CoreStr lineOf(const char *text, size_t length, const CoreArray *starts, int lines, int i)
{
    size_t begin = *CORE_ARRAY_AT(starts, size_t, (size_t)i);
    size_t end = i + 1 < lines ? *CORE_ARRAY_AT(starts, size_t, (size_t)i + 1) - 1 : length;
    if (i + 1 == lines && end > begin && text[end - 1] == '\n') {
        end--;   /* the text's last line break */
    }
    if (end > begin && text[end - 1] == '\r') {
        end--;
    }
    return core_str_make(text + begin, end - begin);
}

void UITextInserts::add(int line, CoreStr text, const UITextLexer *lexer)
{
    Insert in;
    size_t at = 0, i;
    int    state = 0;
    remove(line);
    in.line = line;
    in.length = text.len;
    in.text = (char *)core_alloc(text.len + 1);
    memcpy(in.text, text.ptr, text.len);
    in.text[text.len] = '\0';
    core_array_init(&in.starts, sizeof(size_t));
    core_array_init(&in.states, sizeof(int));
    for (i = 0; i < text.len; i = at) {   /* a line break ending the text starts no line */
        const char *nl = (const char *)memchr(text.ptr + i, '\n', text.len - i);
        core_array_append(&in.starts, &i);
        at = nl ? (size_t)(nl - text.ptr) + 1 : text.len;
    }
    in.lines = (int)in.starts.count;
    for (int k = 0; lexer && k < in.lines; k++) {
        core_array_append(&in.states, &state);
        core_array_clear(&_tokens);
        state = lexer->lexLine(lineOf(in.text, in.length, &in.starts, in.lines, k), state,
                               &_tokens);
    }
    for (i = 0; i < _inserts.count && CORE_ARRAY_AT(&_inserts, Insert, i)->line < line; i++) {
    }
    core_array_insert(&_inserts, i, &in);
    _widest = -1;
}

bool UITextInserts::remove(int line)
{
    int i = find(line);
    if (i < 0) {
        return false;
    }
    drop(CORE_ARRAY_AT(&_inserts, Insert, (size_t)i));
    core_array_remove(&_inserts, (size_t)i);
    _widest = -1;
    return true;
}

bool UITextInserts::shows(int line, CoreStr text) const
{
    int i = find(line);
    if (i < 0) {
        return false;
    }
    const Insert *in = CORE_ARRAY_AT(&_inserts, Insert, (size_t)i);
    return in->length == text.len && memcmp(in->text, text.ptr, text.len) == 0;
}

void UITextInserts::update(const UITextChange &change)
{
    int    moved = change.newEnd.line - change.oldEnd.line;
    size_t i = 0;
    while (i < _inserts.count) {
        Insert *in = CORE_ARRAY_AT(&_inserts, Insert, i);
        if (in->line > change.start.line && in->line <= change.oldEnd.line) {
            drop(in);   /* its line removed (joined to the edit's first) */
            core_array_remove(&_inserts, i);
            _widest = -1;
            continue;
        }
        if (in->line > change.oldEnd.line) {
            in->line += moved;
        }
        i++;
    }
}

int UITextInserts::widest(int tab) const
{
    if (_widest >= 0 && _widestTab == tab) {
        return _widest;
    }
    _widest = 0;
    _widestTab = tab;
    for (size_t i = 0; i < _inserts.count; i++) {
        const Insert *in = CORE_ARRAY_AT(&_inserts, Insert, i);
        for (int k = 0; k < in->lines; k++) {
            int n = uiTextColumns(lineOf(in->text, in->length, &in->starts, in->lines, k), tab);
            _widest = n > _widest ? n : _widest;
        }
    }
    return _widest;
}

int UITextInserts::shownRow(int i) const
{
    int line = CORE_ARRAY_AT(&_inserts, Insert, (size_t)i)->line;
    int row = _rows.rowOfLine(line);
    return _rows.lineOfRow(row) == line ? row : -1;
}

int UITextInserts::at(int row, int *line, int *before) const
{
    int acc = 0;
    for (size_t i = 0; i < _inserts.count; i++) {
        const Insert *in = CORE_ARRAY_AT(&_inserts, Insert, i);
        int           b = shownRow((int)i), first;
        if (b < 0 || in->lines == 0) {
            continue;
        }
        first = b + acc + 1;
        if (row < first) {
            break;
        }
        if (row < first + in->lines) {
            *line = row - first;
            *before = acc;
            return (int)i;
        }
        acc += in->lines;
    }
    *line = -1;
    *before = acc;
    return -1;
}

int UITextInserts::rowCount() const
{
    int n = _rows.rowCount();
    for (size_t i = 0; i < _inserts.count; i++) {
        if (shownRow((int)i) >= 0) {
            n += CORE_ARRAY_AT(&_inserts, Insert, i)->lines;
        }
    }
    return n;
}

int UITextInserts::rowOfLine(int line) const
{
    int row = _rows.rowOfLine(line), acc = 0;
    for (size_t i = 0; i < _inserts.count; i++) {
        int b = shownRow((int)i);
        if (b >= row) {
            break;
        }
        if (b >= 0) {
            acc += CORE_ARRAY_AT(&_inserts, Insert, i)->lines;
        }
    }
    return row + acc;
}

int UITextInserts::lineOfRow(int row) const
{
    int k, before, i = at(row, &k, &before);
    return i >= 0 ? lineAt(i) : _rows.lineOfRow(row - before);
}

bool UITextInserts::insertedLine(int row, CoreStr *text, int *state) const
{
    int k, before, i = at(row, &k, &before);
    if (i < 0) {
        return false;
    }
    const Insert *in = CORE_ARRAY_AT(&_inserts, Insert, (size_t)i);
    *text = lineOf(in->text, in->length, &in->starts, in->lines, k);
    *state = in->states.count ? *CORE_ARRAY_AT(&in->states, int, (size_t)k) : -1;
    return true;
}

bool UITextInserts::insertedAt(int row, int *line, int *index) const
{
    int before, i = at(row, index, &before);
    if (i < 0) {
        return false;
    }
    *line = lineAt(i);
    return true;
}

int UITextInserts::rowOfInserted(int line, int index) const
{
    int i = find(line);
    if (i < 0 || shownRow(i) < 0 || index < 0 ||
        index >= CORE_ARRAY_AT(&_inserts, Insert, (size_t)i)->lines) {
        return -1;
    }
    return rowOfLine(line) + 1 + index;
}

bool UITextInserts::insertedText(int row, CoreStr *text) const
{
    int state;
    return insertedLine(row, text, &state);
}

int UITextInserts::ownRow(int row, bool after) const
{
    int k, before, i = at(row, &k, &before);
    if (i < 0) {
        return row;
    }
    return after ? row - k + CORE_ARRAY_AT(&_inserts, Insert, (size_t)i)->lines : row - k - 1;
}
