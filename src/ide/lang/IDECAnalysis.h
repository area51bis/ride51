/*
 * ide/lang/IDECAnalysis.h - What the names of a C or C++ file mean (04 §3,
 * D-046, D-047): the file's types (typedefs, struct/union/enum/class
 * tags, and names used as types in declarations), functions, macros,
 * enumerators and global variables, the members of its types, and inside
 * each function its parameters and local variables with the lines where
 * each is seen (from its declaration to the end of its block). Names from
 * the files it includes come from IDEHeaders.
 *
 * It colours the editor (nameKind), and keeps every declaration in an
 * index (IDEFileIndex) with how it was declared, its type and its
 * documentation comment, for completion, documentation and going to a
 * declaration (IDEAssist).
 *
 * Documentation comments: "///" and "//!" lines, and "/" "** ... *" "/"
 * or "/" "*! ... *" "/" blocks, right above a declaration (no blank line
 * between), or after it on its line ("///<", or any of them after code).
 * Doxygen's "@brief" and "\brief" are dropped; other commands are kept as
 * written.
 *
 * The analysis is tolerant, not a compiler's parser: it reads the tokens
 * of the language's lexer (IDESpecLexer) and recognizes declarations by
 * their shape. A statement is a declaration when it starts with a type
 * keyword, a storage class, a known type, or two names in a row ("Sprite
 * s;", "BITMAP *b;"); in a declarator the last name before '(' '[' '='
 * ',' ';' is the one declared, the names before it are types (the last
 * of them, or the tag after struct/union/enum/class, is its named type).
 * Function bodies, blocks, enum bodies and initializers are followed by
 * their braces. In struct, union and class bodies, the names declared are
 * members of that type, and the bodies of methods are read as functions
 * of their class (so is "Class::method").
 *
 * Limits: no preprocessing (every branch of #if is read; a macro that
 * hides braces or declarations confuses the shapes); C++ is read as C
 * with classes (no templates, overloads or scopes of namespaces); K&R
 * parameter declarations are not seen.
 *
 * Ownership: owns its tokens and tables; the indexes of included files
 * belong to the IDEHeaders given to analyze(), which must outlive the
 * answers. Thread-safety: analyze() on one thread at a time; the rest
 * reads only.
 */
#ifndef IDE_LANG_C_ANALYSIS_H
#define IDE_LANG_C_ANALYSIS_H

#include "ide/lang/IDEDocumentAnalysis.h"
#include "ide/lang/IDEFileIndex.h"
#include "ide/lang/IDESpecLexer.h"
#include "ide/lang/IDESymbolTable.h"
#include "ui/UIStringList.h"
#include "ui/UITooltipContent.h"
#include "ui/text/UICompletions.h"
#include "ui/text/UITextNames.h"

class IDEHeaders;

class IDECAnalysis : public IDEIndexedAnalysis {
public:
    explicit IDECAnalysis(const IDESpecLexer &lexer);
    virtual ~IDECAnalysis();

    virtual void analyze(const CoreStr *lines, int count, const char *file,
                         IDEHeaders *headers);
    virtual UITokenKind nameKind(int line, CoreStr name, UITokenKind guess) const;

    virtual const IDEFileIndex &index() const { return _index; }

    virtual const IDESpecLexer &lexer() const { return _lexer; }
    virtual const IDEIncludeSyntax *includeSyntax() const;
    /* The file's own symbols (not its includes'), sealed. */
    const IDESymbolTable &symbols() const { return _own; }
    /* What it includes, as written: "<stdio.h>", "\"game.h\"". */
    const UIStringList   &includes() const { return _includes; }
    /* The indexes of the files it includes, to any depth. */
    virtual int           includedCount() const { return (int)_includedIndexes.count; }
    virtual const IDEFileIndex &included(int i) const
    {
        return **CORE_ARRAY_AT(&_includedIndexes, const IDEFileIndex *, (size_t)i);
    }
    /* Hands its index over to `out` (IDEHeaders keeps those of headers). */
    void                  takeIndex(IDEFileIndex *out);
    /* Functions with a body found (tests). */
    int                   functionCount() const { return (int)_functions.count; }
    /* The function whose body holds `line`, or -1; its definition. */
    virtual int           functionAt(int line) const;
    virtual int           functionDef(int function) const;
    virtual void          localsAt(int line, CoreArray *out) const;

private:
    struct Token;
    struct Function;
    struct Declarator;
    struct Specifiers;
    struct DocLine;
    enum Context { FILE_SCOPE, BLOCK_SCOPE, MEMBER_SCOPE };

    const IDESpecLexer &_lexer;
    CoreArray           _tokens;      /* Token: the code, without comments or directives */
    CoreArray           _raw;         /* UIToken: one line being lexed */
    CoreArray           _functions;   /* Function, in the order of their lines */
    CoreArray           _locals;      /* int: definitions of parameters and locals, by function */
    CoreArray           _members;     /* int: definitions of members, by line */
    CoreArray           _docs;        /* DocLine, by line */
    CoreArena           _scratch;     /* texts kept while analysing */
    CoreStrBuf          _text;        /* a text being built */
    CoreArray           _typeNames;   /* CoreStr: types declared so far (while analysing) */
    CoreArray           _includedIndexes;   /* const IDEFileIndex * */
    IDEFileIndex        _index;
    IDESymbolTable      _own;
    IDESymbolTable      _included;
    UIStringList        _includes;
    int                 _function;    /* the function being read, or -1 */
    int                 _struct;      /* the type whose body is being read, or -1 */
    size_t              _declaration; /* the first token of the declaration being read */
    int                 _anonymous;   /* types without a tag so far */

    void tokenize(const CoreStr *lines, int count);
    void directive(const CoreStr &line, int number, size_t count);
    void comment(CoreStr text, int line, bool afterCode, bool continued);

    const Token &at(size_t p) const;
    bool isOp(size_t p, char c) const;
    bool isKeyword(size_t p, const char *word) const;
    bool isName(size_t p) const;
    bool isType(size_t p) const;
    bool isDeclarationWord(size_t p) const;
    size_t matching(size_t p) const;
    CoreStr text(size_t p) const;

    int  scope(size_t &p, Context context);
    void statement(size_t &p, Context context);
    bool startsDeclaration(size_t p, Context context) const;
    void declaration(size_t &p, Context context, size_t end);
    void declarator(size_t &p, size_t end, Declarator *d);
    CoreStr tagged(size_t &p);
    void enumerators(size_t &p, CoreStr type);
    void skipStatement(size_t &p);
    void skipInitializer(size_t &p, size_t end);
    int  declare(const Declarator &d, const Specifiers &s, Context context, bool isTypedef);
    void functionBody(size_t &p, const Declarator &d, int def);
    void parameters(size_t open, size_t close);
    void addLocal(const Declarator &d, const Specifiers &s, UITokenKind kind);
    void markType(size_t p);
    void closeLocals(size_t from, int line);

    /* Building definitions. */
    IDEDefinition blank(CoreStr name, UITokenKind kind, int line, int column);
    int           define(const Declarator &d, const Specifiers &s, UITokenKind kind);
    const char   *keepTokens(size_t from, size_t to, long skip, bool storage);
    void          appendTokens(size_t from, size_t to, long skip, bool storage);
    const char   *docFor(int first, int line);

    IDECAnalysis(const IDECAnalysis &);
    IDECAnalysis &operator=(const IDECAnalysis &);
};

#endif /* IDE_LANG_C_ANALYSIS_H */
