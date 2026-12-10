/*
 * ui/text/UICodeScan.h - Reading a text as code by the kinds of its tokens (04 §2): the
 * brackets outside comments and strings, and the ranges they and the words, strings,
 * statements and lines make. The code editor's matched brace and its Extend Selection (D-081,
 * IntelliJ's Ctrl+W) are read through it.
 *
 * extend() gives the smallest range that holds a range and more, of these (each from the
 * range's ends): the word there, then with the brackets after it (a call: "cell(x, y)"); a
 * string's text, then the string with its quotes; a comment; the statement (from its line's
 * start, or the ';', '{' or '}' before it on that line, to its line's end or its ';', or past
 * the block it opens on its line or the next: a whole function, "if (x) { ... }"; brackets left
 * open take the lines up to their closer); its lines without the blanks around them; what the
 * brackets around it hold without the blanks around it, then all of it, then with the
 * brackets; a conditional's branch (the lines between its #if, #elif, #else and #endif, without
 * the blanks around them; from a directive's line, what the whole conditional holds), then the
 * whole #if ... #endif; the whole text. It works alike with
 * ';' (C) and without (Z51, assembly).
 *
 * Brackets and statements are looked for up to MAX_LINES lines away.
 * Ownership: refers to the code (UICodeKinds), which must outlive it; keeps the kinds of the
 * last line read. Thread-safety: none.
 */
#ifndef UI_TEXT_CODE_SCAN_H
#define UI_TEXT_CODE_SCAN_H

#include "ui/text/UITextHistory.h"

/* The text and the kind of each of its bytes (UITokenKind, as its lexer gives them). */
class UICodeKinds {
public:
    virtual ~UICodeKinds();
    virtual const UITextBuffer &codeText() const = 0;
    /* The kinds of the bytes of `line` into `out` (uint8_t, one per byte). */
    virtual void                codeKinds(int line, CoreArray *out) = 0;
};

class UICodeScan {
public:
    enum { MAX_LINES = 5000 };

    explicit UICodeScan(UICodeKinds &code);
    ~UICodeScan();

    /* Whether the byte at `at` is code (not a comment's or a string's). */
    bool isCode(UITextPos at);
    /* The bracket that matches the one of `pair` ("()") at `from`, looked for forward
     * (`step` 1) or backward (-1), counting only code; false: none. */
    bool findMatch(UITextPos from, const char *pair, int step, UITextPos *out);
    /* The smallest range larger than [from, to) that holds it (see above); false: the whole
     * text already. */
    bool extend(UITextPos from, UITextPos to, UITextSelection *out);

private:
    struct Range {
        UITextPos from, to;
    };

    UICodeKinds        &_code;
    const UITextBuffer &_text;
    CoreArray           _kinds;   /* uint8_t: of line _line */
    int                 _line;
    Range               _best;    /* extend()'s, while looking */
    bool                _found;

    uint8_t kindAt(UITextPos at);
    char    byteAt(UITextPos at) const;
    /* The byte before or after `*at` (across line breaks), within MAX_LINES of `origin`. */
    bool    back(UITextPos *at, int origin) const;
    bool    forward(UITextPos *at, int origin) const;
    bool    isBlank(UITextPos at);
    UITextPos nextCode(UITextPos at, UITextPos end);

    /* Takes `r` when it holds [from, to), is larger and is smaller than the best yet. */
    void consider(UITextPos from, UITextPos to, const Range &r);
    void word(UITextPos from, UITextPos to);
    void token(UITextPos from, UITextPos to);
    void lines(UITextPos from, UITextPos to);
    /* The innermost brackets around [from, to): `open`, `close`; false: none. */
    bool enclosing(UITextPos from, UITextPos to, UITextPos *open, UITextPos *close);
    void statement(UITextPos from, UITextPos to, const Range &within);
    /* The directive line `line` is (a Directive), DIRECTIVE_NONE: none. */
    int  directive(int line);
    /* `ends`: the range's first line taken when it opens or splits a conditional, its last
     * when it splits or closes one (a range on a directive's line) */
    void conditional(UITextPos from, UITextPos to, bool ends);
    /* `r` without the blanks (and, `comments`, the comments) at its ends. */
    Range trimmed(Range r, bool comments);
};

#endif /* UI_TEXT_CODE_SCAN_H */
