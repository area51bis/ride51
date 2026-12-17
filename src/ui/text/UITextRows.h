/*
 * ui/text/UITextRows.h - The rows a text view shows its lines in (04 §2):
 * a line a row, but for lines hidden by folded code (UICodeFolds) and
 * rows of lines that are not the text's, shown after a line (UITextInserts).
 * A hidden line belongs to the row of the shown line before its run; an
 * inserted row belongs to the line it follows. The view (UITextArea) draws
 * and scrolls by rows, and the editor's vertical moves (UITextEditor) step
 * over hidden lines and inserted rows through them.
 *
 * Thread-safety: none.
 */
#ifndef UI_TEXT_TEXT_ROWS_H
#define UI_TEXT_TEXT_ROWS_H

#include "core/str.h"

class UITextRows {
public:
    virtual ~UITextRows();
    /* The rows of the text (its shown lines and inserted rows). */
    virtual int rowCount() const = 0;
    /* The row `line` shows in: a hidden line's is the row of the shown line before it. */
    virtual int rowOfLine(int line) const = 0;
    /* The shown line of `row` (0 <= row < rowCount()); an inserted row's, the line it follows. */
    virtual int lineOfRow(int row) const = 0;
    /* An inserted row's text; false for a line's own row. */
    virtual bool insertedText(int row, CoreStr *text) const;
    /* `row` when it is a line's own; for an inserted row, the row of the line it follows, or
     * (`after`) the first row past its line's inserted rows (rowCount() at the end). */
    virtual int  ownRow(int row, bool after) const;
};

#endif /* UI_TEXT_TEXT_ROWS_H */
