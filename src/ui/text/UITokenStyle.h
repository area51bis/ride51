/*
 * ui/text/UITokenStyle.h - How each kind of token looks (04 §2, D-045,
 * D-047): the theme role it is coloured in (SYNTAX_*), and the letter that
 * marks a name of that kind in lists of names (completion, symbols). One
 * table for the code editor and those lists.
 *
 * Thread-safety: read-only tables.
 */
#ifndef UI_TEXT_TOKEN_STYLE_H
#define UI_TEXT_TOKEN_STYLE_H

#include "ui/UITheme.h"
#include "ui/text/UITextLexer.h"

class UITokenStyle {
public:
    static UIRole   role(UITokenKind kind);
    /* 'f' function, 'T' type, 'v' local... ; 0 for kinds that are no name. */
    static uint32_t badge(UITokenKind kind);
};

#endif /* UI_TEXT_TOKEN_STYLE_H */
