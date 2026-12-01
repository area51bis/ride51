/*
 * ui/text/UITextNames.h - What a name means where it stands (04 §3,
 * D-046): the colour of a name by its meaning (a parameter, a local
 * variable, a type the program defined), which a lexer cannot know. The
 * IDE's language services implement it from their analysis of the whole
 * text; the ui knows no language.
 *
 * The code editor asks for the names the lexer gave as NAME, FUNCTION,
 * TYPE or CONSTANT (its guess from the line alone); the answer replaces
 * that kind, or returns it unchanged when the name is unknown. It also
 * asks which lines the preprocessor leaves out (an #if's branch not
 * taken: inactive code), shown all in one dim colour (SYNTAX_INACTIVE).
 *
 * Thread-safety: nameKind must not change the object.
 */
#ifndef UI_TEXT_TEXT_NAMES_H
#define UI_TEXT_TEXT_NAMES_H

#include "ui/text/UITextLexer.h"

class UITextNames {
public:
    virtual ~UITextNames();
    /* The kind of `name` on line `line` (from 0), which the lexer took as
     * `guess`. */
    virtual UITokenKind nameKind(int line, CoreStr name, UITokenKind guess) const = 0;
    /* Whether line `line` (from 0) is inactive code; none by default. */
    virtual bool inactiveLine(int line) const
    {
        (void)line;
        return false;
    }
};

#endif /* UI_TEXT_TEXT_NAMES_H */
