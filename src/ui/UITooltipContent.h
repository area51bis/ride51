/*
 * ui/UITooltipContent.h - What a tooltip shows (D-047): plain text, or, for
 * code, a line of code coloured by syntax (a declaration, the signature of
 * a call) with a range emphasized (the parameter being typed), the text
 * that documents it, and a dimmed footer (where it is declared).
 *
 * Each part may be empty; a plain tooltip has only text. The roles give
 * the colour of each byte of the code (none: the tooltip's colour).
 *
 * Ownership: owns copies of everything. Thread-safety: none.
 */
#ifndef UI_TOOLTIP_CONTENT_H
#define UI_TOOLTIP_CONTENT_H

#include "core/array.h"
#include "ui/UIString.h"
#include "ui/UITheme.h"
#include "ui/UIWrappedText.h"

/* The parts of a tooltip as a look paints them (UILook::paintTooltip). */
struct UITooltipView {
    const char   *code;
    size_t        codeLen;
    const UIRole *roles;     /* one per byte of `code`, or NULL */
    int           emBegin;   /* bytes [emBegin, emEnd) of `code`; -1: none */
    int           emEnd;
    const char   *text;
    size_t        textLen;
    const char   *footer;
    size_t        footerLen;
};

class UITooltipContent {
public:
    UIString code;
    UIString text;
    UIString footer;
    int      emBegin;
    int      emEnd;

    UITooltipContent();
    explicit UITooltipContent(const UIString &plain);
    UITooltipContent(const UITooltipContent &other);
    UITooltipContent &operator=(const UITooltipContent &other);
    ~UITooltipContent();

    void clear();
    bool empty() const { return code.empty() && text.empty() && footer.empty(); }
    bool equals(const UITooltipContent &other) const;
    /* The colour of each byte of the code (`count` roles; 0: none). */
    void setRoles(const UIRole *roles, size_t count);
    UITooltipView view() const;

private:
    CoreArray _roles;   /* UIRole */
};

/* The lines of each part of a tooltip, wrapped at `chars` characters
 * (the looks lay them out). */
struct UITooltipLines {
    UIWrappedText code;
    UIWrappedText text;
    UIWrappedText footer;

    UITooltipLines(const UITooltipView &view, int chars);
    /* Characters of the longest line of any part. */
    int widest() const;
};

#endif /* UI_TOOLTIP_CONTENT_H */
