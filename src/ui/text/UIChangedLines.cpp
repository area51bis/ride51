/*
 * ui/text/UIChangedLines.cpp - Lines that differ from a point (see the header).
 */
#include "ui/text/UIChangedLines.h"

#include <string.h>

/* FNV-1a of a line. */
static uint32_t lineHash(CoreStr text)
{
    uint32_t h = 2166136261u;
    size_t   i;
    for (i = 0; i < text.len; i++) {
        h = (h ^ (uint8_t)text.ptr[i]) * 16777619u;
    }
    return h;
}

UIChangedLines::UIChangedLines()
{
    Span   none = { 0, -1 };
    size_t zero = 0;
    core_strbuf_init(&_saved);
    core_array_init(&_starts, sizeof(size_t));
    core_array_init(&_hashes, sizeof(uint32_t));
    core_array_init(&_spans, sizeof(Span));
    core_array_append(&_starts, &zero);
    core_array_append(&_spans, &none);   /* a buffer has one empty line */
}

UIChangedLines::~UIChangedLines()
{
    core_strbuf_fini(&_saved);
    core_array_fini(&_starts);
    core_array_fini(&_hashes);
    core_array_fini(&_spans);
}

void UIChangedLines::reset(const UITextBuffer &buffer)
{
    int    i, n = buffer.lineCount();
    size_t zero = 0;

    core_strbuf_clear(&_saved);
    core_array_clear(&_starts);
    core_array_clear(&_hashes);
    core_array_resize(&_spans, (size_t)n);
    core_array_append(&_starts, &zero);
    for (i = 0; i < n; i++) {
        CoreStr  text = buffer.line(i);
        uint32_t h = lineHash(text);
        Span    *s = CORE_ARRAY_AT(&_spans, Span, (size_t)i);
        core_strbuf_append(&_saved, text.ptr, text.len);
        core_array_append(&_starts, &_saved.len);
        core_array_append(&_hashes, &h);
        s->first = s->last = i;
    }
}

UIChangedLines::Span UIChangedLines::span(int line) const
{
    Span none = { 0, -1 };
    return line >= 0 && line < (int)_spans.count ? *CORE_ARRAY_AT(&_spans, Span, (size_t)line)
                                                 : none;
}

/* The lines the change makes come from those between the line before it and the line after
 * it, and from those the lines it replaced came from. */
void UIChangedLines::update(const UITextChange &change)
{
    int    removed = change.oldEnd.line - change.start.line;
    int    added = change.newEnd.line - change.start.line;
    int    first = change.start.line, k;
    size_t old = _spans.count;
    Span   from;
    Span  *s;

    from.first = first > 0 ? span(first - 1).first : 0;
    from.last = first + removed + 1 < (int)old ? span(first + removed + 1).last : savedCount() - 1;
    for (k = first; k <= first + removed; k++) {
        Span own = span(k);
        if (own.first <= own.last) {
            from.first = CORE_MIN(from.first, own.first);
            from.last = CORE_MAX(from.last, own.last);
        }
    }
    /* Lines first + 1 .. first + removed go, first + 1 .. first + added come. */
    if (added > removed) {
        core_array_resize(&_spans, old + (size_t)(added - removed));
    }
    s = CORE_ARRAY_DATA(&_spans, Span);
    memmove(s + first + 1 + added, s + first + 1 + removed,
            (old - (size_t)(first + 1 + removed)) * sizeof(Span));
    _spans.count = old + (size_t)added - (size_t)removed;
    for (k = first; k <= first + added; k++) {
        s[k] = from;
    }
}

bool UIChangedLines::changed(const UITextBuffer &buffer, int line) const
{
    Span     from = span(line);
    CoreStr  text = buffer.line(line);
    uint32_t h = lineHash(text);
    int      k;

    for (k = CORE_MAX(from.first, 0); k <= from.last && k < savedCount(); k++) {
        size_t a = *CORE_ARRAY_AT(&_starts, size_t, (size_t)k);
        size_t b = *CORE_ARRAY_AT(&_starts, size_t, (size_t)k + 1);
        if (*CORE_ARRAY_AT(&_hashes, uint32_t, (size_t)k) == h && text.len == b - a &&
            memcmp(text.ptr, _saved.data + a, text.len) == 0) {
            return false;
        }
    }
    return true;
}
