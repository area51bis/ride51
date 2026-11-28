/*
 * ui/text/UITextBuffer.cpp - Text as an array of lines (see the header).
 */
#include "ui/text/UITextBuffer.h"

#include <string.h>

#include "core/alloc.h"

struct UITextLine {
    char *text;       /* NULL while empty and never grown */
    int   length;
    int   capacity;
};

enum { MIN_LINE_CAPACITY = 16 };

static void lineReserve(UITextLine *line, int length);
static void lineAppend(UITextLine *line, const char *text, int length);

UITextBufferListener::~UITextBufferListener()
{
}

UITextBuffer::UITextBuffer()
{
    core_array_init(&_lines, sizeof(Line));
    core_array_init(&_listeners, sizeof(UITextBufferListener *));
    openLines(0, 1);
}

UITextBuffer::~UITextBuffer()
{
    closeLines(0, lineCount());
    core_array_fini(&_lines);
    core_array_fini(&_listeners);
}

UITextBuffer::Line &UITextBuffer::at(int index) const
{
    return *CORE_ARRAY_AT(&_lines, Line, (size_t)index);
}

static void lineReserve(UITextLine *line, int length)
{
    if (length > line->capacity) {
        int capacity = CORE_MAX(CORE_MAX(line->capacity * 2, (int)MIN_LINE_CAPACITY), length);
        line->text = (char *)core_realloc(line->text, (size_t)capacity);
        line->capacity = capacity;
    }
}

static void lineAppend(UITextLine *line, const char *text, int length)
{
    if (length > 0) {
        lineReserve(line, line->length + length);
        memcpy(line->text + line->length, text, (size_t)length);
        line->length += length;
    }
}

/* Inserts `count` empty lines before `index`. */
void UITextBuffer::openLines(int index, int count)
{
    size_t old = _lines.count;
    Line  *lines;

    core_array_resize(&_lines, old + (size_t)count);   /* zeroed: empty lines */
    lines = CORE_ARRAY_DATA(&_lines, Line);
    memmove(lines + index + count, lines + index, (old - (size_t)index) * sizeof(Line));
    memset(lines + index, 0, (size_t)count * sizeof(Line));
}

/* Removes `count` lines from `index`. */
void UITextBuffer::closeLines(int index, int count)
{
    Line *lines = CORE_ARRAY_DATA(&_lines, Line);
    int   i;

    for (i = index; i < index + count; ++i) {
        core_free(lines[i].text);
    }
    memmove(lines + index, lines + index + count,
            (_lines.count - (size_t)(index + count)) * sizeof(Line));
    _lines.count -= (size_t)count;
}

void UITextBuffer::setText(const char *text, size_t length)
{
    replace(uiTextPos(0, 0), end(), text, length);
}

CoreStr UITextBuffer::line(int index) const
{
    const Line &l = at(index);
    return core_str_make(l.text ? l.text : "", (size_t)l.length);
}

int UITextBuffer::lineLength(int index) const
{
    return at(index).length;
}

UITextPos UITextBuffer::end() const
{
    return uiTextPos(lineCount() - 1, lineLength(lineCount() - 1));
}

bool UITextBuffer::isValid(UITextPos pos) const
{
    return pos.line >= 0 && pos.line < lineCount() && pos.column >= 0 &&
           pos.column <= lineLength(pos.line);
}

UITextPos UITextBuffer::clamp(UITextPos pos) const
{
    if (pos.line < 0) {
        return uiTextPos(0, 0);
    }
    if (pos.line >= lineCount()) {
        return end();
    }
    return uiTextPos(pos.line, CORE_MAX(0, CORE_MIN(pos.column, lineLength(pos.line))));
}

void UITextBuffer::appendText(CoreStrBuf *out, UITextPos from, UITextPos to) const
{
    int line;

    CORE_ASSERT(isValid(from) && isValid(to) && from <= to);
    for (line = from.line; line <= to.line; ++line) {
        CoreStr text = this->line(line);
        int     first = line == from.line ? from.column : 0;
        int     last = line == to.line ? to.column : (int)text.len;
        core_strbuf_append(out, text.ptr + first, (size_t)(last - first));
        if (line < to.line) {
            core_strbuf_append_char(out, '\n');
        }
    }
}

size_t UITextBuffer::distance(UITextPos from, UITextPos to) const
{
    size_t total = 0;
    int    line;

    CORE_ASSERT(isValid(from) && isValid(to) && from <= to);
    for (line = from.line; line < to.line; ++line) {
        total += (size_t)lineLength(line) + 1;
    }
    return total + (size_t)to.column - (size_t)from.column;
}

/* The first line keeps its text before `from` and takes the new text up
 * to its first break; each further break opens a line; the text after
 * `to` goes to the end of the last one. */
UITextPos UITextBuffer::replace(UITextPos from, UITextPos to, const char *text, size_t length)
{
    UITextChange change;
    CoreStrBuf   tail;
    const char  *end = text + length;
    const char  *p;
    const char  *nl;
    int          breaks = 0;
    int          lineIndex = from.line;
    Line        *line;

    CORE_ASSERT(isValid(from) && isValid(to) && from <= to);
    CORE_VERIFY(length <= 0x7FFFFFFF);
    for (p = text; p < end && (nl = (const char *)memchr(p, '\n', (size_t)(end - p))); p = nl + 1) {
        ++breaks;
    }
    core_strbuf_init(&tail);
    core_strbuf_append(&tail, at(to.line).text + to.column,
                       (size_t)(at(to.line).length - to.column));
    closeLines(from.line + 1, to.line - from.line);
    openLines(from.line + 1, breaks);
    line = &at(from.line);
    line->length = from.column;
    for (p = text; p < end && (nl = (const char *)memchr(p, '\n', (size_t)(end - p))); p = nl + 1) {
        lineAppend(line, p, (int)(nl - p));
        line = &at(++lineIndex);
    }
    lineAppend(line, p, (int)(end - p));
    change.start = from;
    change.oldEnd = to;
    change.newEnd = uiTextPos(lineIndex, line->length);
    lineAppend(line, core_strbuf_view(&tail).ptr, (int)core_strbuf_view(&tail).len);
    core_strbuf_fini(&tail);
    notify(change);
    return change.newEnd;
}

void UITextBuffer::addListener(UITextBufferListener *listener)
{
    core_array_append(&_listeners, &listener);
}

void UITextBuffer::removeListener(UITextBufferListener *listener)
{
    size_t i;

    for (i = 0; i < _listeners.count; ++i) {
        if (*CORE_ARRAY_AT(&_listeners, UITextBufferListener *, i) == listener) {
            core_array_remove(&_listeners, i);
            return;
        }
    }
}

void UITextBuffer::notify(const UITextChange &change)
{
    size_t i;

    for (i = 0; i < _listeners.count; ++i) {
        (*CORE_ARRAY_AT(&_listeners, UITextBufferListener *, i))->textChanged(change);
    }
}
