/*
 * ui/text/UIChangedLines.h - Which lines of a buffer differ from the text
 * as it was at a point (the file read or saved): what Strip trailing
 * spaces on Save takes for "Modified lines" (04 §2).
 *
 * It keeps a copy of the lines at that point (reset()) and, for every
 * line of the buffer, the lines of that copy it may come from, kept in
 * step with the changes (update()): a line no change touched comes from
 * its own; the lines a change makes come from the lines between the
 * line before the change and the line after it (those of their own
 * spans). A line is changed when its text is none of those lines': so a
 * line edited and then undone, deleted and put back, or moved past its
 * neighbour, is not changed; a new line that happens to be the same as a
 * line next to it is not either (a diff would match it too).
 *
 * Ownership: does not own the buffer; owns its copy. Thread-safety: none.
 */
#ifndef UI_TEXT_CHANGED_LINES_H
#define UI_TEXT_CHANGED_LINES_H

#include "ui/text/UITextBuffer.h"

class UIChangedLines {
public:
    UIChangedLines();
    ~UIChangedLines();

    /* The text of `buffer` now is the point no line differs from. */
    void reset(const UITextBuffer &buffer);
    /* After `change`. */
    void update(const UITextChange &change);

    /* Whether line `line` of `buffer` (the buffer reset and updated) differs from its line
     * at the point. */
    bool changed(const UITextBuffer &buffer, int line) const;

private:
    struct Span {
        int first, last;   /* the saved lines a line may come from; first > last: none */
    };
    CoreStrBuf _saved;    /* the lines at the point, one after another */
    CoreArray  _starts;   /* size_t: where each saved line starts in _saved, and its end */
    CoreArray  _hashes;   /* uint32_t per saved line */
    CoreArray  _spans;    /* Span per line of the buffer */

    Span span(int line) const;
    int  savedCount() const { return (int)_hashes.count; }

    UIChangedLines(const UIChangedLines &);
    UIChangedLines &operator=(const UIChangedLines &);
};

#endif /* UI_TEXT_CHANGED_LINES_H */
