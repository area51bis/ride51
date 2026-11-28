/*
 * ui/text/UILineWidths.cpp - Widths of the lines (see the header).
 */
#include "ui/text/UILineWidths.h"

#include <string.h>

#include "ui/text/UITextColumns.h"

UILineWidths::UILineWidths() : _widest(0), _count(1)
{
    int zero = 0;
    core_array_init(&_widths, sizeof(int));
    core_array_append(&_widths, &zero);   /* a buffer has one empty line */
}

UILineWidths::~UILineWidths()
{
    core_array_fini(&_widths);
}

/* A line of `width` is gone or changed. */
void UILineWidths::forget(int width)
{
    if (width == _widest && _count > 0) {
        _count--;
    }
}

void UILineWidths::measure(const UITextBuffer &buffer, int line, int tabWidth)
{
    int w = uiTextColumns(buffer.line(line), tabWidth);

    *CORE_ARRAY_AT(&_widths, int, (size_t)line) = w;
    if (_count == 0) {
        return;   /* found again when asked */
    }
    if (w > _widest) {
        _widest = w;
        _count = 1;
    } else if (w == _widest) {
        _count++;
    }
}

void UILineWidths::reset(const UITextBuffer &buffer, int tabWidth)
{
    int i;

    core_array_resize(&_widths, (size_t)buffer.lineCount());
    _widest = 0;
    _count = 1;
    for (i = 0; i < buffer.lineCount(); ++i) {
        measure(buffer, i, tabWidth);
    }
}

void UILineWidths::update(const UITextBuffer &buffer, const UITextChange &change, int tabWidth)
{
    int    removed = change.oldEnd.line - change.start.line;
    int    added = change.newEnd.line - change.start.line;
    int    first = change.start.line, i;
    size_t old = _widths.count;
    int   *w;

    for (i = first; i <= first + removed; ++i) {
        forget(width(i));
    }
    /* Lines first + 1 .. first + removed go, first + 1 .. first + added come. */
    if (added > removed) {
        core_array_resize(&_widths, old + (size_t)(added - removed));
    }
    w = CORE_ARRAY_DATA(&_widths, int);
    memmove(w + first + 1 + added, w + first + 1 + removed,
            (old - (size_t)(first + 1 + removed)) * sizeof(int));
    _widths.count = old + (size_t)added - (size_t)removed;
    for (i = first; i <= first + added; ++i) {
        measure(buffer, i, tabWidth);
    }
}

int UILineWidths::widest()
{
    size_t i;

    if (_count == 0) {
        const int *w = CORE_ARRAY_DATA(&_widths, int);
        _widest = 0;
        for (i = 0; i < _widths.count; ++i) {
            if (w[i] > _widest) {
                _widest = w[i];
                _count = 1;
            } else if (w[i] == _widest) {
                _count++;
            }
        }
    }
    return _widest;
}
