/*
 * ui/UIWrappedText.h - Breaks UTF-8 text into lines of a given width
 * (static text, message boxes, tooltips).
 *
 * Widths are in characters (code points). Lines break at spaces; a word
 * longer than the width is split. '\n' always ends a line (a final '\n'
 * adds no empty line). The spaces where a line breaks belong to no line;
 * leading spaces of a paragraph are kept.
 *
 * Ownership: the lines refer to the text by offsets; the text itself is not
 * copied, so keep it unchanged while the lines are used.
 * Thread-safety: none (one object, one thread).
 */
#ifndef UI_WRAPPED_TEXT_H
#define UI_WRAPPED_TEXT_H

#include "core/array.h"

/* One line: bytes [offset, offset + len) of the wrapped text. */
struct UITextSpan {
    size_t offset;
    size_t len;
    int    chars;
};

class UIWrappedText {
public:
    UIWrappedText();
    ~UIWrappedText();

    /* Replaces the lines with those of `text` at `width` characters (at
     * least 1). Empty text has no lines. */
    void wrap(const char *text, size_t len, int width);

    int        lineCount() const { return (int)_lines.count; }
    UITextSpan line(int i) const { return *CORE_ARRAY_AT(&_lines, UITextSpan, (size_t)i); }
    /* Characters of the longest line. */
    int        widest() const { return _widest; }

private:
    CoreArray _lines;   /* UITextSpan */
    int       _widest;

    void wrapParagraph(const char *text, size_t begin, size_t end, int width);
    void addLine(const char *text, size_t begin, size_t end);

    UIWrappedText(const UIWrappedText &);
    UIWrappedText &operator=(const UIWrappedText &);
};

#endif /* UI_WRAPPED_TEXT_H */
