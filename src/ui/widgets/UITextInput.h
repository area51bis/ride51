/*
 * ui/widgets/UITextInput.h - Single-line text field (spec §4.3).
 *
 * Editing keys and mouse as every UITextEdit (Home/End go to the ends of
 * the text; triple-click selects all of it). Gaining the focus selects the
 * whole text, as in classic dialogs, so typing replaces it. Dragging past
 * an edge scrolls one character per move.
 *
 * Text longer than the field scrolls horizontally; the look marks hidden
 * text at either side. Every change made by the user sends
 * UI_NOTIFY_CHANGED; setText does not.
 *
 * Limits: those of UITextEdit; only the first line of a pasted or set text
 * is kept, and control characters (tabs too) are dropped.
 */
#ifndef UI_WIDGETS_TEXT_INPUT_H
#define UI_WIDGETS_TEXT_INPUT_H

#include "ui/widgets/UITextEdit.h"

class UITextInput : public UITextEdit {
public:
    enum { MIN_CHARS = 6 };   /* minimumSize */

    /* `maxChars` limits the length in characters (0 = no limit). */
    explicit UITextInput(int maxChars = 0);
    virtual ~UITextInput();

    virtual void paint(UIPaintContext &ctx);
    virtual void layout();
    /* Room for its text size (default 20 characters). */
    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const { return o == UI_HORIZONTAL; }
    virtual void onFocusChanged(bool focused);
    /* A keyboard context menu opens under the cursor. */
    virtual UIPoint contextMenuPoint() const;

protected:
    /* The part of the widget that shows the text field. Default: all of it;
     * a combo input leaves room for its drop-down arrow. */
    virtual UIRect fieldRect() const;

    virtual UITextPos positionAt(int x, int y) const;
    virtual void      scrollToCursor();

private:
    int _first;   /* first visible character */

    int visibleChars() const;
    int cursorColumn() const { return editor().column(cursor()); }
    int columns() const;
};

#endif /* UI_WIDGETS_TEXT_INPUT_H */
