#include "ui/UIWrappedText.h"

#include "core/str.h"

UIWrappedText::UIWrappedText() : _widest(0)
{
    core_array_init(&_lines, sizeof(UITextSpan));
}

UIWrappedText::~UIWrappedText()
{
    core_array_fini(&_lines);
}

static size_t skipSpaces(const char *text, size_t i, size_t end)
{
    while (i < end && text[i] == ' ') {
        i++;
    }
    return i;
}

/* Adds bytes [begin, end) as a line, without its trailing spaces. */
void UIWrappedText::addLine(const char *text, size_t begin, size_t end)
{
    UITextSpan span;
    while (end > begin && text[end - 1] == ' ') {
        end--;
    }
    span.offset = begin;
    span.len = end - begin;
    span.chars = (int)core_utf8_count(text + begin, span.len);
    _widest = CORE_MAX(_widest, span.chars);
    core_array_append(&_lines, &span);
}

/* Greedy wrapping of one paragraph (no '\n' inside [begin, end)). */
void UIWrappedText::wrapParagraph(const char *text, size_t begin, size_t end, int width)
{
    size_t start = begin, i = begin;
    size_t lastSpace = begin;   /* start of the last run of spaces after a word */
    int chars = 0;

    while (i < end) {
        uint32_t cp;
        size_t step = core_utf8_decode(text + i, end - i, &cp);

        if (chars == width) {   /* the line is full and another character comes */
            size_t next;
            if (cp == ' ') {
                addLine(text, start, i);
                next = skipSpaces(text, i, end);
            } else if (lastSpace > start) {
                addLine(text, start, lastSpace);
                next = skipSpaces(text, lastSpace, end);
            } else {
                addLine(text, start, i);   /* a word longer than the line */
                next = i;
            }
            start = i = lastSpace = next;
            chars = 0;
            continue;
        }
        if (cp == ' ' && i > start && text[i - 1] != ' ') {
            lastSpace = i;
        }
        chars++;
        i += step;
    }
    if (start < end || start == begin) {   /* not when only break spaces were left */
        addLine(text, start, end);
    }
}

void UIWrappedText::wrap(const char *text, size_t len, int width)
{
    size_t pos = 0;

    core_array_clear(&_lines);
    _widest = 0;
    width = CORE_MAX(width, 1);
    while (pos < len) {
        size_t end = pos;
        while (end < len && text[end] != '\n') {
            end++;
        }
        wrapParagraph(text, pos, end, width);
        pos = end + 1;
    }
}
