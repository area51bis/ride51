/*
 * ui/text/UILineWidths.h - The display width of every line of a buffer and
 * the widest of them, kept in step with the changes (D-040): what a view
 * needs for its horizontal scroll bar without measuring the whole text at
 * each keystroke.
 *
 * The owner tells it every change of the buffer (UITextBufferListener's
 * change) with update(). A change costs the lines it touches plus moving
 * the array of widths when lines come or go; when the widest line gets
 * narrower or goes, the widest is found again in the array of widths
 * (integers, not text) the next time it is asked.
 *
 * Ownership: does not own the buffer. Thread-safety: none.
 */
#ifndef UI_TEXT_LINE_WIDTHS_H
#define UI_TEXT_LINE_WIDTHS_H

#include "ui/text/UITextBuffer.h"

class UILineWidths {
public:
    UILineWidths();
    ~UILineWidths();

    /* Measures every line again (after a change of tab width, say). */
    void reset(const UITextBuffer &buffer, int tabWidth);
    /* After `change` was made to `buffer`. */
    void update(const UITextBuffer &buffer, const UITextChange &change, int tabWidth);

    int width(int line) const { return *CORE_ARRAY_AT(&_widths, int, (size_t)line); }
    int widest();

private:
    CoreArray _widths;   /* int per line */
    int       _widest;
    int       _count;    /* lines as wide as _widest (0: find it again) */

    UILineWidths(const UILineWidths &);
    UILineWidths &operator=(const UILineWidths &);

    void forget(int width);
    void measure(const UITextBuffer &buffer, int line, int tabWidth);
};

#endif /* UI_TEXT_LINE_WIDTHS_H */
