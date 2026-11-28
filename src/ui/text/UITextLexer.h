/*
 * ui/text/UITextLexer.h - What the code editor needs from a language to
 * colour its text (04 §3, D-040): the tokens of one line, restartable per
 * line. The IDE's language services implement it (ide/lang); the ui
 * knows no language.
 *
 * A lexer reads one line at a time, starting in the state the previous
 * line ended in (0 at the start of the text), and gives the state at the
 * line's end: a block comment or a string that goes on is carried this
 * way. States are small integers the lexer defines; a line lexes the same
 * whenever it starts in the same state, so the editor keeps the state at
 * the start of every line (UILineStates) and lexes only the lines it
 * shows.
 *
 * Thread-safety: lexLine must not change the lexer (it may run for any
 * line at any time).
 */
#ifndef UI_TEXT_TEXT_LEXER_H
#define UI_TEXT_TEXT_LEXER_H

#include "core/array.h"
#include "core/str.h"

/* What a token is, as far as colouring goes (one theme role each,
 * SYNTAX_*). */
enum UITokenKind {
    UI_TOKEN_TEXT,           /* identifiers, spaces: the editor's colour */
    UI_TOKEN_KEYWORD,
    UI_TOKEN_TYPE,
    UI_TOKEN_COMMENT,
    UI_TOKEN_STRING,
    UI_TOKEN_NUMBER,
    UI_TOKEN_PREPROCESSOR,
    UI_TOKEN_DIRECTIVE,      /* assembler directives, batch commands */
    UI_TOKEN_REGISTER,
    UI_TOKEN_LABEL,
    UI_TOKEN_OPERATOR,
    UI_TOKEN_FUNCTION,       /* a function's name, where it is called or defined */
    UI_TOKEN_CONSTANT,       /* constants and macros */
    UI_TOKEN_FIELD,          /* a member of a structure or class */
    UI_TOKEN_ESCAPE,         /* inside strings: \n, %d */
    UI_TOKEN_NAME,           /* a name the lexer cannot tell (shown as text) */
    UI_TOKEN_MACRO,          /* the kinds below need the meaning (UITextNames) */
    UI_TOKEN_PARAMETER,
    UI_TOKEN_LOCAL,          /* a local variable */
    UI_TOKEN_GLOBAL,         /* a global variable */
    UI_TOKEN_KIND_COUNT
};

/* A run of a line: bytes [start, start + length) are of one kind. */
struct UIToken {
    int         start;
    int         length;
    UITokenKind kind;
};

class UITextLexer {
public:
    virtual ~UITextLexer();
    /* Lexes `line` starting in `state`; appends its tokens (in order, not
     * overlapping; bytes not covered are text) to `tokens` (UIToken) when
     * it is not NULL, and returns the state at the end of the line. */
    virtual int lexLine(CoreStr line, int state, CoreArray *tokens) const = 0;
};

#endif /* UI_TEXT_TEXT_LEXER_H */
