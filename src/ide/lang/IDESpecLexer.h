/*
 * ide/lang/IDESpecLexer.h - One lexer for many languages (04 §3, 11 §2):
 * what tells C from Z80 assembly or a batch file is a descriptor
 * (IDELexerSpec: comments, strings, numbers, keyword tables, labels),
 * not code per language. It colors the editor (UITextLexer); the
 * parsers and indexers of the language services come later.
 *
 * Keywords are looked up by binary search in sorted tables (lower case for
 * languages that ignore case). A name that is no keyword is told apart
 * by where it stands (D-045), as far as the spec allows: the name after
 * "struct" is a type, a name before '(' a function, a name after '.' or
 * "->" a member, a NAME_IN_CAPITALS a constant or a macro, a name ending
 * in "_t" a type. Inside strings, escapes ("\n") and printf conversions
 * ("%-5d") have their own kind. A preprocessor line colors its directive
 * ("#include", and the file or the macro it names); the rest is lexed as
 * code. Variables, parameters and the program's own types need the
 * language's parser (later): they are plain text here.
 *
 * A block may be in another language (`embedded`): after the keyword
 * `embedWord`, from the next '{' to the '}' that closes it (one outside
 * the other language's comments and strings), the text is lexed by that
 * language's lexer: Z51's asm { } and asm fn bodies are Z80 assembly.
 *
 * Folding (UITextFolder, D-119): the blocks the spec says fold: its
 * brackets (`foldBrackets`, outside comments and strings), its block
 * comments over several lines, and the directives that open and close
 * blocks (`foldWords`: "#if" and "#endif", an assembler's MACRO and ENDM),
 * a closing word closing the last opening word of its group. A closing
 * word after a label alone (an assembler's "main ENDP") is placed at the
 * label: its statement starts the line.
 *
 * States: 0 plain; 1 inside a block comment; 2 a preprocessor line
 * continued with '\'; 3 + quote index a string continued with '\';
 * STATE_EMBEDDED + the other lexer's state inside an embedded block.
 *
 * Thread-safety: lexLine keeps no state (const).
 */
#ifndef IDE_LANG_SPEC_LEXER_H
#define IDE_LANG_SPEC_LEXER_H

#include "ui/text/UICodeFolds.h"
#include "ui/text/UITextLexer.h"

/* A sorted table of words and the kind they are. */
struct IDEKeywords {
    const char *const *words;
    size_t             count;
    UITokenKind        kind;
};

/* A directive that opens or closes a block that folds: an opening and a closing of the same
 * `group` make one ("#if", "#endif"). A preprocessor directive is written without blanks
 * after its first character; a language that ignores case, in lower case. */
struct IDEFoldWord {
    const char *word;
    int         group;
    bool        open;
};

struct IDELexerSpec {
    const char *const *lineComments;     /* prefixes (";", "//"); NULL-ended */
    const char        *blockOpen;        /* "/" "*" or NULL */
    const char        *blockClose;
    const char        *quotes;           /* characters that open strings */
    char               escape;           /* inside strings ('\\'), or 0 */
    char               preprocessor;     /* first character of a directive line, or 0 */
    bool               caseSensitive;
    const IDEKeywords *keywords;
    size_t             keywordSets;
    const char        *identifierStart;  /* besides letters and '_' */
    const char        *numberPrefixes;   /* before a hex or binary digit: "$#%" */
    const char        *operators;        /* characters colored as operators */
    bool               labels;           /* assembly: "name:" and names in column 0 */
    bool               batch;            /* REM and "::" comments, ":label", %vars% */
    bool               ini;              /* [section], key = value */
    /* Telling names apart (all optional: zero leaves names plain). */
    const char *const *typeIntroducers;  /* the next name is a type: "struct"; NULL-ended */
    const char *const *members;          /* the next name is a member: ".", "->"; NULL-ended */
    const char        *typeSuffix;       /* names ending so are types: "_t" */
    bool               calls;            /* a name before '(' is a function */
    bool               capitalConstants; /* NAMES_IN_CAPITALS are constants or macros */
    bool               formats;          /* printf conversions in "strings" */
    bool               names;            /* names it cannot tell are NAME tokens, for
                                          * the language's analysis (UITextNames) */
    /* A block in another language (optional): after the keyword `embedWord`, from the next
     * '{' to its '}', lexed by `embedded()`'s lexer (a function: the other language's lexer is
     * the registry's, not the spec's). */
    const char        *embedWord;
    const UITextLexer *(*embedded)();
    /* Folding (optional): brackets in pairs, the opening first ("{}[]"), and the directives
     * that open and close blocks (ended by a NULL word). */
    const char        *foldBrackets;
    const IDEFoldWord *foldWords;
    /* A character that makes a comment of a line it starts, in its first column (GNU as's
     * '*' for the 68000), or 0. */
    char               columnComment;
};

class IDESpecLexer : public UITextLexer, public UITextFolder {
public:
    /* Checks (debug builds) that every table is sorted, and in lower case
     * when the language ignores case: binary search needs it. */
    explicit IDESpecLexer(const IDELexerSpec &spec);

    virtual int lexLine(CoreStr line, int state, CoreArray *tokens) const;
    virtual void foldMarks(CoreStr line, int state, int end, const UIToken *tokens, int count,
                           CoreArray *marks) const;
    /* Whether the spec has blocks that fold. */
    bool         folds() const;

    const IDELexerSpec &spec() const { return _spec; }
    /* The kind of `word` in the spec's tables (TEXT when none). */
    UITokenKind keywordKind(const char *word, size_t length) const;

    enum { STATE_PLAIN, STATE_BLOCK, STATE_PREPROCESSOR, STATE_STRING, STATE_EMBEDDED = 256 };

private:
    struct Line;

    /* What a byte can start, from the spec (one table look-up per byte
     * instead of comparing every prefix and set). */
    enum {
        CAN_COMMENT = 1 << 0,   /* a line comment or a block comment */
        IS_QUOTE = 1 << 1,
        IS_OPERATOR = 1 << 2,
        STARTS_WORD = 1 << 3,   /* letters, '_', identifierStart */
        IN_WORD = 1 << 4,       /* also digits */
        NUMBER_PREFIX = 1 << 5
    };

    const IDELexerSpec &_spec;
    unsigned char       _classes[256];

    unsigned classOf(char c) const { return _classes[(unsigned char)c]; }

    int         lexCode(Line &lx, size_t i, bool directive) const;
    /* From byte `i`, inside an embedded block, its lexer in `state`. */
    int         lexEmbedded(Line &lx, size_t i, int state) const;
    int         lexDirective(Line &lx, size_t at) const;
    void        addString(Line &lx, size_t start, size_t end, char quote) const;
    UITokenKind nameKind(const Line &lx, size_t start, size_t end) const;
    size_t      memberAt(CoreStr line, size_t at) const;
    /* The mark of `token` when it is a directive of foldWords (false: none). */
    bool        foldWord(CoreStr line, const UIToken &token, UIFoldMark *mark) const;
};

#endif /* IDE_LANG_SPEC_LEXER_H */
