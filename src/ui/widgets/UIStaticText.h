/*
 * ui/widgets/UIStaticText.h - Read-only text of several lines, wrapped to
 * the widget's width (dialog explanations, message boxes).
 *
 * Unlike UILabel, the text has no hotkey ('&' is a plain character) and may
 * span several lines: it is wrapped at spaces (UIWrappedText) whenever the
 * text or the width changes. Lines beyond the height are not shown. It does
 * not take the focus and has no input.
 */
#ifndef UI_WIDGETS_STATIC_TEXT_H
#define UI_WIDGETS_STATIC_TEXT_H

#include "ui/UIString.h"
#include "ui/UIWidget.h"
#include "ui/UIWrappedText.h"

class UIStaticText : public UIWidget {
public:
    explicit UIStaticText(const char *text);

    void setText(const char *text);
    const UIString &text() const { return _text; }

    /* Height (units) the text needs at `width` units. Needs a look. */
    int heightForWidth(int width) const;

    virtual void   paint(UIPaintContext &ctx);
    virtual void   layout();
    /* The text wrapped at its text size's columns (setTextSize; none: one
     * line per paragraph), as wide as its widest line. */
    virtual UISize preferredSize() const;

private:
    UIString      _text;
    UIWrappedText _lines;
    int           _wrapChars;   /* width of the current wrapping; -1 = stale */

    void rewrap(const UILook &look);
};

#endif /* UI_WIDGETS_STATIC_TEXT_H */
