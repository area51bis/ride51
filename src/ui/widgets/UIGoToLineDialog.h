/*
 * ui/widgets/UIGoToLineDialog.h - Asks for a line, and optionally a
 * column, to go to in a code editor (04 §2): "Line[:column]", both from
 * 1, as IntelliJ's Go to line. It opens with the cursor's place.
 *
 * Ownership: owns its controls. Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_GO_TO_LINE_DIALOG_H
#define UI_WIDGETS_GO_TO_LINE_DIALOG_H

#include "ui/widgets/UIInputDialog.h"

class UIGoToLineDialog : public UIInputDialog {
public:
    /* `line` and `column` (from 1) are shown first; `lines` is how many
     * the text has. */
    UIGoToLineDialog(int line, int column, int lines);

    /* After OK: where to go, from 1 (column 1 when none was given). */
    int line() const { return _line; }
    int column() const { return _column; }

    /* "12" or "12:5", numbers from 1; false for anything else. */
    static bool parse(const char *text, int *line, int *column);

protected:
    virtual bool accept(const char *text);

private:
    int _line;
    int _column;
};

#endif /* UI_WIDGETS_GO_TO_LINE_DIALOG_H */
