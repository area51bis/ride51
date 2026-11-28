#include "ide/lang/IDECAnalysis.h"

#include "ide/lang/IDEAssist.h"
#include "ide/lang/IDEHeaders.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

/* The longest declaration or type kept as text; longer ones end in "...". */
enum { MAX_TEXT = 200 };

/* A token of the code: where it is and what the lexer said. */
struct IDECAnalysis::Token {
    int         line;
    int         column;   /* in bytes */
    const char *text;     /* into the lines analysed (valid during analyze) */
    uint32_t    length;
    UITokenKind kind;
};

/* A function with a body: its lines, its definition, and its parameters
 * and locals (_locals[localsBegin, localsEnd)). */
struct IDECAnalysis::Function {
    int    firstLine, lastLine;
    size_t localsBegin, localsEnd;
    int    def;
};

/* One declarator being read: tokens [first, end) after the specifiers
 * of its declaration; the name and what goes around it start at `lead`. */
struct IDECAnalysis::Declarator {
    long    name;         /* token of the name declared, or -1 */
    bool    function;     /* name(parameters) */
    size_t  open, close;  /* its parentheses */
    int     specifiers;   /* keywords and types before the name */
    size_t  first, lead, end;
    CoreStr base;         /* the named type in its specifiers */
    CoreStr qualifier;    /* Class:: before the name */
};

/* The specifiers of a declaration, shared by its declarators: tokens
 * [first, end), and the named type among them. */
struct IDECAnalysis::Specifiers {
    size_t  first, end;
    CoreStr base;
};

/* A line of documentation comments: its text without the comment marks;
 * `trailing` when it documents the declaration on its own line. */
struct IDECAnalysis::DocLine {
    int         line;
    bool        trailing;
    const char *text;
    uint32_t    length;
};

/* Words that start a declaration (sorted: binary search). */
static const char *const DECLARATION_WORDS[] = {
    "_Bool", "_Complex", "auto", "bool", "char", "class", "const", "double", "enum",
    "explicit", "extern", "float", "friend", "inline", "int", "long", "mutable", "register",
    "restrict", "short", "signed", "static", "struct", "typedef", "union", "unsigned",
    "virtual", "void", "volatile", "wchar_t",
};

/* Words that say how a name is stored, not what type it is (sorted). */
static const char *const STORAGE_WORDS[] = {
    "auto", "explicit", "extern", "friend", "inline", "mutable", "register", "static",
    "typedef", "virtual",
};

/* Words between ':' and '{' of a class that name no base (sorted). */
static const char *const ACCESS_WORDS[] = {
    "private", "protected", "public", "virtual",
};

static bool inTable(const char *const *table, size_t count, CoreStr w)
{
    size_t lo = 0, hi = count;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        int    c = core_str_cmp(w, core_str_from_cstr(table[mid]));
        if (c == 0) {
            return true;
        }
        if (c < 0) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return false;
}

IDECAnalysis::IDECAnalysis(const IDESpecLexer &lexer)
    : _lexer(lexer), _function(-1), _struct(-1), _declaration(0), _anonymous(0)
{
    core_array_init(&_tokens, sizeof(Token));
    core_array_init(&_raw, sizeof(UIToken));
    core_array_init(&_functions, sizeof(Function));
    core_array_init(&_locals, sizeof(int));
    core_array_init(&_members, sizeof(int));
    core_array_init(&_docs, sizeof(DocLine));
    core_array_init(&_typeNames, sizeof(CoreStr));
    core_array_init(&_includedIndexes, sizeof(const IDEFileIndex *));
    core_arena_init(&_scratch, 0);
    core_strbuf_init(&_text);
}

IDECAnalysis::~IDECAnalysis()
{
    core_array_fini(&_tokens);
    core_array_fini(&_raw);
    core_array_fini(&_functions);
    core_array_fini(&_locals);
    core_array_fini(&_members);
    core_array_fini(&_docs);
    core_array_fini(&_typeNames);
    core_array_fini(&_includedIndexes);
    core_arena_fini(&_scratch);
    core_strbuf_fini(&_text);
}

/* ---- Tokens -------------------------------------------------------------- */

const IDECAnalysis::Token &IDECAnalysis::at(size_t p) const
{
    return *CORE_ARRAY_AT(&_tokens, Token, p);
}

CoreStr IDECAnalysis::text(size_t p) const
{
    return core_str_make(at(p).text, at(p).length);
}

bool IDECAnalysis::isOp(size_t p, char c) const
{
    return p < _tokens.count && at(p).kind == UI_TOKEN_OPERATOR && at(p).length == 1 &&
           at(p).text[0] == c;
}

bool IDECAnalysis::isKeyword(size_t p, const char *word) const
{
    return p < _tokens.count && at(p).kind == UI_TOKEN_KEYWORD &&
           core_str_eq_cstr(text(p), word);
}

/* A name a declaration may declare or use as a type. */
bool IDECAnalysis::isName(size_t p) const
{
    UITokenKind k = p < _tokens.count ? at(p).kind : UI_TOKEN_TEXT;
    return k == UI_TOKEN_NAME || k == UI_TOKEN_FUNCTION || k == UI_TOKEN_TYPE ||
           k == UI_TOKEN_CONSTANT;
}

bool IDECAnalysis::isDeclarationWord(size_t p) const
{
    return p < _tokens.count && at(p).kind == UI_TOKEN_KEYWORD &&
           inTable(DECLARATION_WORDS, CORE_ARRAY_COUNT(DECLARATION_WORDS), text(p));
}

/* A type: the lexer's (library types, "_t", after "struct"), one this
 * file declared so far, or one of its includes. */
bool IDECAnalysis::isType(size_t p) const
{
    UITokenKind k;
    CoreStr     name;
    size_t      i;
    if (p >= _tokens.count) {
        return false;
    }
    if (at(p).kind == UI_TOKEN_TYPE) {
        return true;
    }
    name = text(p);
    for (i = 0; i < _typeNames.count; i++) {
        if (core_str_eq(*CORE_ARRAY_AT(&_typeNames, CoreStr, i), name)) {
            return true;
        }
    }
    return _included.find(name, &k) && k == UI_TOKEN_TYPE;
}

/* The bracket that closes the one at `p` ('(', '[' or '{'); the end of
 * the tokens if it never closes. */
size_t IDECAnalysis::matching(size_t p) const
{
    int depth = 0;
    for (; p < _tokens.count; p++) {
        if (isOp(p, '(') || isOp(p, '[') || isOp(p, '{')) {
            depth++;
        } else if (isOp(p, ')') || isOp(p, ']') || isOp(p, '}')) {
            if (--depth == 0) {
                return p;
            }
        }
    }
    return _tokens.count;
}

static bool startsWith(CoreStr s, const char *prefix)
{
    return core_str_starts_with(s, core_str_from_cstr(prefix));
}

static CoreStr trimmed(CoreStr s)
{
    while (s.len > 0 && (s.ptr[0] == ' ' || s.ptr[0] == '\t')) {
        s.ptr++;
        s.len--;
    }
    while (s.len > 0 && (s.ptr[s.len - 1] == ' ' || s.ptr[s.len - 1] == '\t')) {
        s.len--;
    }
    return s;
}

/* Whether a comment documents a declaration (see the header). */
static bool isDocComment(CoreStr c)
{
    return (startsWith(c, "///") && !startsWith(c, "////")) || startsWith(c, "//!") ||
           (startsWith(c, "/**") && !startsWith(c, "/**/") && !startsWith(c, "/***")) ||
           startsWith(c, "/*!");
}

/* A documentation comment on `line` (`continued`: a line inside a block
 * opened above): its text without the marks. */
void IDECAnalysis::comment(CoreStr c, int line, bool afterCode, bool continued)
{
    DocLine d;
    bool    trailing = afterCode;

    if (_docs.count > 0 && CORE_ARRAY_AT(&_docs, DocLine, _docs.count - 1)->line == line) {
        return;   /* one per line */
    }
    if (core_str_ends_with(c, CORE_STR_LIT("*/"))) {
        c.len -= 2;
    }
    if (continued) {
        c = trimmed(c);
        if (c.len > 0 && c.ptr[0] == '*') {
            c.ptr++;
            c.len--;
        }
    } else {
        c.ptr += 3;
        c.len = c.len >= 3 ? c.len - 3 : 0;
        if (c.len > 0 && c.ptr[0] == '<') {
            trailing = true;
            c.ptr++;
            c.len--;
        }
    }
    c = trimmed(c);
    if (startsWith(c, "@brief ") || startsWith(c, "\\brief ")) {
        c.ptr += 7;
        c.len -= 7;
    }
    d.line = line;
    d.trailing = trailing;
    d.text = core_arena_strndup(&_scratch, c.ptr, c.len);
    d.length = (uint32_t)c.len;
    core_array_append(&_docs, &d);
}

/* #define NAME and #include <file>: the rest of a directive is no code.
 * `count` raw tokens of line `number`. */
void IDECAnalysis::directive(const CoreStr &line, int number, size_t count)
{
    const UIToken *t = CORE_ARRAY_AT(&_raw, UIToken, 0);
    const UIToken *next = count > 1 ? CORE_ARRAY_AT(&_raw, UIToken, 1) : NULL;
    const char    *w = line.ptr + t->start + 1;
    const char    *end = line.ptr + t->start + t->length;
    size_t         i, codeEnd = (size_t)(t->start + t->length);

    for (i = 1; i < count; i++) {
        const UIToken *r = CORE_ARRAY_AT(&_raw, UIToken, i);
        CoreStr        c = core_str_make(line.ptr + r->start, (size_t)r->length);
        if (r->kind == UI_TOKEN_COMMENT) {
            if (isDocComment(c)) {
                comment(c, number, true, false);
            }
        } else {
            codeEnd = (size_t)(r->start + r->length);
        }
    }
    while (w < end && (*w == ' ' || *w == '\t')) {
        w++;
    }
    if (!next) {
        return;
    }
    if (end - w == 6 && memcmp(w, "define", 6) == 0) {
        CoreStr        name = core_str_make(line.ptr + next->start, (size_t)next->length);
        size_t         after = (size_t)(next->start + next->length), close = after;
        CoreStr        value;
        IDEDefinition  d;
        _own.add(name, UI_TOKEN_MACRO);
        d = blank(name, UI_TOKEN_MACRO, number, next->start);
        if (after < line.len && line.ptr[after] == '(') {
            const char *paren = (const char *)memchr(line.ptr + after, ')', line.len - after);
            close = paren ? (size_t)(paren - line.ptr) + 1 : line.len;
            d.params = _index.keep(core_str_make(line.ptr + after, close - after));
        }
        value = trimmed(core_str_make(line.ptr + close, codeEnd > close ? codeEnd - close : 0));
        if (value.len > 0 && value.ptr[value.len - 1] == '\\') {
            value = trimmed(core_str_make(value.ptr, value.len - 1));
        }
        d.detail = _index.keep(core_str_make(value.ptr, CORE_MIN(value.len, (size_t)MAX_TEXT)));
        d.signature = _index.keep(trimmed(core_str_make(
            line.ptr + t->start, CORE_MIN(codeEnd - (size_t)t->start, (size_t)MAX_TEXT))));
        d.doc = docFor(number, number);
        _index.add(d);
    } else if (end - w == 7 && memcmp(w, "include", 7) == 0 && next->kind == UI_TOKEN_STRING) {
        _includes.add(UIString(line.ptr + next->start, (size_t)next->length).cStr());
    }
}

const IDEIncludeSyntax *IDECAnalysis::includeSyntax() const
{
    static const char *const WORDS[] = { "include", NULL };
    static const IDEIncludeSyntax SYNTAX = { WORDS, NULL };
    return &SYNTAX;
}

void IDECAnalysis::tokenize(const CoreStr *lines, int count)
{
    int  line, state = 0;
    bool docBlock = false;   /* inside a documentation block comment */

    for (line = 0; line < count; line++) {
        int    next;
        size_t i;
        bool   continued = state == IDESpecLexer::STATE_PREPROCESSOR;
        bool   inBlock = state == IDESpecLexer::STATE_BLOCK;
        bool   code = false;

        core_array_clear(&_raw);
        next = _lexer.lexLine(lines[line], state, &_raw);
        state = next;
        if (continued) {
            continue;
        }
        if (_raw.count > 0 && CORE_ARRAY_AT(&_raw, UIToken, 0)->kind == UI_TOKEN_PREPROCESSOR) {
            directive(lines[line], line, _raw.count);
            continue;
        }
        for (i = 0; i < _raw.count; i++) {
            const UIToken *r = CORE_ARRAY_AT(&_raw, UIToken, i);
            CoreStr        c = core_str_make(lines[line].ptr + r->start, (size_t)r->length);
            Token         *t;
            if (r->kind == UI_TOKEN_COMMENT) {
                bool goesOn = i == 0 && inBlock;   /* a block opened above */
                bool closes = core_str_ends_with(c, CORE_STR_LIT("*/")) &&
                              (goesOn || c.len >= 4);
                if (goesOn ? docBlock : isDocComment(c)) {
                    comment(c, line, code, goesOn);
                }
                if (!goesOn && startsWith(c, "/*")) {
                    docBlock = !closes && isDocComment(c);
                } else if (closes) {
                    docBlock = false;
                }
                continue;
            }
            code = true;
            t = (Token *)core_array_push(&_tokens);
            t->line = line;
            t->column = r->start;
            t->text = c.ptr;
            t->length = (uint32_t)c.len;
            t->kind = r->kind;
        }
    }
}

/* ---- Text of declarations ------------------------------------------------ */

/* Appends tokens [from, to) to _text as the source spaced them, but for
 * token `skip`, storage words unless `storage`, and bodies ("{...}"). */
void IDECAnalysis::appendTokens(size_t from, size_t to, long skip, bool storage)
{
    const char *end = NULL;
    int         line = -1;
    size_t      p;

    for (p = from; p < to && p < _tokens.count && _text.len <= MAX_TEXT; p++) {
        const Token &t = at(p);
        if ((long)p == skip || (!storage && t.kind == UI_TOKEN_KEYWORD &&
                                inTable(STORAGE_WORDS, CORE_ARRAY_COUNT(STORAGE_WORDS), text(p)))) {
            continue;
        }
        if (_text.len > 0 && (t.line != line || t.text != end) &&
            _text.data[_text.len - 1] != ' ') {
            core_strbuf_append_char(&_text, ' ');
        }
        if (isOp(p, '{')) {
            core_strbuf_append_cstr(&_text, "{...}");
            p = matching(p);
            end = p < _tokens.count ? at(p).text + 1 : NULL;
        } else {
            core_strbuf_append(&_text, t.text, t.length);
            end = t.text + t.length;
        }
        line = p < _tokens.count ? at(p).line : line;
    }
    if (_text.len > MAX_TEXT) {
        core_strbuf_truncate(&_text, MAX_TEXT);
        core_strbuf_append_cstr(&_text, "...");
    }
}

const char *IDECAnalysis::keepTokens(size_t from, size_t to, long skip, bool storage)
{
    core_strbuf_clear(&_text);
    appendTokens(from, to, skip, storage);
    return _index.keep(trimmed(core_strbuf_view(&_text)));
}

/* The documentation of a declaration that starts on line `first` and
 * names it on `line`: the comment lines right above, then the one after
 * it on its line. */
const char *IDECAnalysis::docFor(int first, int line)
{
    size_t lo = 0, hi = _docs.count, top, k;

    while (lo < hi) {   /* the first doc line at `first` or after */
        size_t mid = (lo + hi) / 2;
        if (CORE_ARRAY_AT(&_docs, DocLine, mid)->line < first) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    top = lo;
    while (top > 0) {
        const DocLine *d = CORE_ARRAY_AT(&_docs, DocLine, top - 1);
        if (d->trailing || d->line != first - (int)(lo - top) - 1) {
            break;
        }
        top--;
    }
    core_strbuf_clear(&_text);
    for (k = top; k < lo; k++) {
        const DocLine *d = CORE_ARRAY_AT(&_docs, DocLine, k);
        if (d->length == 0 && _text.len == 0) {
            continue;   /* "/" "**" alone */
        }
        core_strbuf_append(&_text, d->text, d->length);
        core_strbuf_append_char(&_text, '\n');
    }
    for (k = lo; k < _docs.count && CORE_ARRAY_AT(&_docs, DocLine, k)->line <= line; k++) {
        const DocLine *d = CORE_ARRAY_AT(&_docs, DocLine, k);
        if (d->line == line && d->trailing) {
            core_strbuf_append(&_text, d->text, d->length);
        }
    }
    while (_text.len > 0 && strchr("\n ", _text.data[_text.len - 1])) {
        core_strbuf_truncate(&_text, _text.len - 1);
    }
    return _index.keep(core_strbuf_view(&_text));
}

IDEDefinition IDECAnalysis::blank(CoreStr name, UITokenKind kind, int line, int column)
{
    IDEDefinition d;
    d.name = _index.keep(name);
    d.nameLength = (uint32_t)name.len;
    d.kind = kind;
    d.line = line;
    d.column = column;
    d.signature = d.detail = d.params = d.typeName = d.scope = d.bases = d.doc = "";
    d.from = 0;
    d.to = INT_MAX;
    d.parent = -1;
    d.function = -1;
    d.body = false;
    return d;
}

/* A definition of the name declarator `d` declares with specifiers `s`. */
int IDECAnalysis::define(const Declarator &d, const Specifiers &s, UITokenKind kind)
{
    size_t        name = (size_t)d.name;
    IDEDefinition def = blank(text(name), kind, at(name).line, at(name).column);
    CoreStr       type = d.base.len > 0 ? d.base : s.base;

    core_strbuf_clear(&_text);
    appendTokens(s.first, s.end, -1, true);
    appendTokens(d.lead, d.end, -1, true);
    def.signature = _index.keep(trimmed(core_strbuf_view(&_text)));
    core_strbuf_clear(&_text);
    appendTokens(s.first, s.end, -1, false);
    appendTokens(d.lead, d.function ? name : d.end, (long)name, false);
    def.detail = _index.keep(trimmed(core_strbuf_view(&_text)));
    if (d.function) {
        def.params = keepTokens(d.open, d.close + 1, -1, true);
    }
    def.typeName = _index.keep(type);
    def.scope = _index.keep(d.qualifier);
    if (kind != UI_TOKEN_PARAMETER) {
        def.doc = docFor(at(s.first).line, at(name).line);
    }
    return _index.add(def);
}

/* ---- Symbols ------------------------------------------------------------- */

/* A name used as a type in a declaration ("Sprite *s"): a type, unless
 * something else already says what it is. */
void IDECAnalysis::markType(size_t p)
{
    UITokenKind k;
    CoreStr     name = text(p);
    if (isType(p) || _included.find(name, &k)) {
        return;
    }
    core_array_append(&_typeNames, &name);
    _own.add(name, UI_TOKEN_TYPE);
}

void IDECAnalysis::addLocal(const Declarator &d, const Specifiers &s, UITokenKind kind)
{
    int def;
    if (_function < 0) {   /* a block outside any function */
        _own.add(text((size_t)d.name), UI_TOKEN_GLOBAL);
        define(d, s, UI_TOKEN_GLOBAL);
        return;
    }
    def = define(d, s, kind);
    _index.at(def).from = at((size_t)d.name).line;
    _index.at(def).to = INT_MAX;   /* until its block closes */
    _index.at(def).function = CORE_ARRAY_AT(&_functions, Function, (size_t)_function)->def;
    core_array_append(&_locals, &def);
}

void IDECAnalysis::closeLocals(size_t from, int line)
{
    size_t i;
    for (i = from; i < _locals.count; i++) {
        IDEDefinition &d = _index.at(*CORE_ARRAY_AT(&_locals, int, i));
        if (d.to == INT_MAX) {
            d.to = line;
        }
    }
}

/* ---- Declarations -------------------------------------------------------- */

/* "struct Tag", "enum Tag { A, B }", "class Tag : public Base { ... }":
 * the tag is a type; a body makes it a definition whose members (or
 * enumerators) follow. Returns the type's name ("@n" without a tag). */
CoreStr IDECAnalysis::tagged(size_t &p)
{
    size_t  keyword = p, bases = 0;
    bool    isEnum = isKeyword(p, "enum");
    long    tag = -1;
    CoreStr name = core_str_make(NULL, 0);

    p++;
    if (isKeyword(p, "class") || isKeyword(p, "struct")) {
        p++;   /* enum class */
    }
    if (isName(p)) {
        name = text(p);
        core_array_append(&_typeNames, &name);
        _own.add(name, UI_TOKEN_TYPE);
        tag = (long)p++;
    }
    if (isOp(p, ':')) {
        bases = p + 1;
        while (p < _tokens.count && !isOp(p, '{') && !isOp(p, ';')) {
            p++;
        }
    }
    if (isOp(p, '{')) {
        char          anonymous[16];
        int           def, outer = _struct;
        IDEDefinition d;
        size_t        q;
        if (tag >= 0) {
            d = blank(name, UI_TOKEN_TYPE, at((size_t)tag).line, at((size_t)tag).column);
        } else {
            snprintf(anonymous, sizeof anonymous, "@%d", ++_anonymous);
            d = blank(core_str_from_cstr(anonymous), UI_TOKEN_TYPE, at(keyword).line,
                      at(keyword).column);
        }
        d.signature = keepTokens(keyword, p, -1, true);
        d.detail = _index.keep(text(keyword));
        d.doc = docFor(at(_declaration).line, at(keyword).line);
        d.body = true;
        core_strbuf_clear(&_text);
        for (q = bases; bases > 0 && q < p; q++) {
            if (isName(q) && !inTable(ACCESS_WORDS, CORE_ARRAY_COUNT(ACCESS_WORDS), text(q))) {
                if (_text.len > 0) {
                    core_strbuf_append_char(&_text, ',');
                }
                core_strbuf_append_str(&_text, text(q));
            }
        }
        d.bases = _index.keep(core_strbuf_view(&_text));
        def = _index.add(d);
        name = core_str_from_cstr(_index.at(def).name);
        if (isEnum) {
            enumerators(p, core_str_from_cstr(_index.at(def).signature));
        } else {
            _struct = def;
            p++;
            scope(p, MEMBER_SCOPE);
            _struct = outer;
        }
    }
    return name;
}

/* The enumerators of the body at `p`, constants of `type` ("enum Mode"). */
void IDECAnalysis::enumerators(size_t &p, CoreStr type)
{
    size_t close = matching(p), q = p + 1;
    while (q < close) {
        int    depth = 0;
        size_t first = q;
        while (q < close && !(depth == 0 && isOp(q, ','))) {
            depth += isOp(q, '(') || isOp(q, '[') ? 1 : isOp(q, ')') || isOp(q, ']') ? -1 : 0;
            q++;
        }
        if (isName(first)) {
            IDEDefinition d = blank(text(first), UI_TOKEN_CONSTANT, at(first).line,
                                    at(first).column);
            _own.add(text(first), UI_TOKEN_CONSTANT);
            d.signature = keepTokens(first, q, -1, true);
            d.detail = _index.keep(type);
            d.doc = docFor(at(first).line, at(first).line);
            _index.add(d);
        }
        q++;
    }
    p = close + 1;
}

/* From '=' to the ',' or ';' (or ')' '}') that ends the declarator. */
void IDECAnalysis::skipInitializer(size_t &p, size_t end)
{
    int depth = 0;
    for (p++; p < end; p++) {
        if (depth == 0 && (isOp(p, ',') || isOp(p, ';') || isOp(p, ')') || isOp(p, '}'))) {
            return;
        }
        if (isOp(p, '(') || isOp(p, '[') || isOp(p, '{')) {
            depth++;
        } else if (isOp(p, ')') || isOp(p, ']') || isOp(p, '}')) {
            depth--;
        }
    }
}

/* Reads specifiers and one declarator up to the token that ends it (not
 * consumed): the last name before '(' '[' '=' ',' ';' is the one
 * declared; names before it are types. After a function's parameters C
 * declares nothing more: names there (with their parentheses) are a
 * compiler's attributes ("__attribute__((x))", z88dk's "__z88dk_fastcall",
 * "__preserves_regs(a, b)"), skipped. */
void IDECAnalysis::declarator(size_t &p, size_t end, Declarator *d)
{
    d->name = -1;
    d->function = false;
    d->open = d->close = 0;
    d->specifiers = 0;
    d->first = d->lead = d->end = p;
    d->base = d->qualifier = core_str_make(NULL, 0);
    while (p < end) {
        if (at(p).kind == UI_TOKEN_KEYWORD) {
            if (isKeyword(p, "struct") || isKeyword(p, "union") || isKeyword(p, "enum") ||
                isKeyword(p, "class")) {
                d->base = tagged(p);
            } else {
                p++;
            }
            d->specifiers++;
            continue;
        }
        if (isName(p) && d->function) {   /* an attribute after the parameters */
            p++;
            if (p < end && isOp(p, '(')) {
                p = matching(p) + 1;
            }
            continue;
        }
        if (isName(p)) {
            if (d->name >= 0) {
                markType((size_t)d->name);
                d->base = text((size_t)d->name);
                d->specifiers++;
            }
            d->name = (long)p;
            d->function = false;
            p++;
            continue;
        }
        if (isOp(p, ':') && isOp(p + 1, ':')) {   /* Class::member */
            if (d->name >= 0) {
                markType((size_t)d->name);
                d->qualifier = text((size_t)d->name);
            }
            d->name = -1;
            p += 2;
            continue;
        }
        if (isOp(p, '(')) {
            size_t close = matching(p), q;
            if (d->name < 0 || isOp(p + 1, '*') || isOp(p + 1, '&') || isOp(p + 1, '^')) {
                /* (*name)(...): a pointer to a function, a variable */
                if (d->name >= 0) {
                    markType((size_t)d->name);
                    d->base = text((size_t)d->name);
                    d->specifiers++;
                    d->name = -1;
                }
                for (q = p + 1; q < close && d->name < 0; q++) {
                    if (isName(q)) {
                        d->name = (long)q;
                    }
                }
                p = close + 1;
                if (p < end && isOp(p, '(')) {
                    p = matching(p) + 1;
                }
                continue;
            }
            d->function = true;
            d->open = p;
            d->close = close;
            p = close + 1;
            continue;
        }
        if (isOp(p, '[')) {
            p = matching(p) + 1;
            continue;
        }
        if (isOp(p, '=') || isOp(p, ',') || isOp(p, ';') || isOp(p, '{') || isOp(p, '}') ||
            isOp(p, ')') || isOp(p, ':')) {
            break;
        }
        p++;   /* '*', '&', '<', numbers... */
    }
    d->end = CORE_MIN(p, end);
    if (d->name >= 0) {   /* '*', '&', '(' and Class:: go with the name */
        size_t q = (size_t)d->name;
        for (;;) {
            if (q > d->first && (isOp(q - 1, '*') || isOp(q - 1, '&') || isOp(q - 1, '(') ||
                                 isOp(q - 1, '^'))) {
                q--;
            } else if (q >= d->first + 3 && isOp(q - 1, ':') && isOp(q - 2, ':') &&
                       isName(q - 3)) {
                q -= 3;
            } else {
                break;
            }
        }
        d->lead = q;
    }
    if (isOp(p, '=') && p < end) {
        skipInitializer(p, end);
    }
}

/* Declares what `d` names; returns its definition. */
int IDECAnalysis::declare(const Declarator &d, const Specifiers &s, Context context,
                          bool isTypedef)
{
    CoreStr name = text((size_t)d.name);
    int     def;

    if (isTypedef) {
        core_array_append(&_typeNames, &name);
        _own.add(name, UI_TOKEN_TYPE);
        return define(d, s, UI_TOKEN_TYPE);
    }
    if (d.function) {
        _own.add(name, UI_TOKEN_FUNCTION);
        def = define(d, s, UI_TOKEN_FUNCTION);
        if (context == MEMBER_SCOPE) {
            _index.at(def).parent = _struct;
            _index.at(def).scope = _index.at(_struct).name;
        }
        return def;
    }
    if (context == MEMBER_SCOPE) {
        def = define(d, s, UI_TOKEN_FIELD);
        _index.at(def).parent = _struct;
        core_array_append(&_members, &def);
        return def;
    }
    if (context == FILE_SCOPE) {
        _own.add(name, UI_TOKEN_GLOBAL);
        return define(d, s, UI_TOKEN_GLOBAL);
    }
    addLocal(d, s, UI_TOKEN_LOCAL);
    return -1;
}

/* The parameters between `open` and `close`: in each, the declarator's
 * name; a lone name is a parameter unless it is a type ("f(Sprite)"). */
void IDECAnalysis::parameters(size_t open, size_t close)
{
    size_t q = open + 1;
    while (q < close) {
        Declarator d;
        Specifiers s;
        s.first = q;
        declarator(q, close, &d);
        if (d.name >= 0 && !(d.specifiers == 0 && isType((size_t)d.name))) {
            s.end = d.lead;
            s.base = d.base;
            addLocal(d, s, UI_TOKEN_PARAMETER);
        }
        while (q < close && !isOp(q, ',')) {
            q++;
        }
        q++;
    }
}

/* At the '{' of the body of the function `d` declared (definition `def`). */
void IDECAnalysis::functionBody(size_t &p, const Declarator &d, int def)
{
    Function f;
    size_t   index = _functions.count;
    int      last;

    f.firstLine = at((size_t)d.name).line;
    f.lastLine = f.firstLine;
    f.localsBegin = _locals.count;
    f.localsEnd = _locals.count;
    f.def = def;
    _index.at(def).body = true;
    core_array_append(&_functions, &f);
    _function = (int)index;
    parameters(d.open, d.close);
    p++;
    last = scope(p, BLOCK_SCOPE);
    closeLocals(CORE_ARRAY_AT(&_functions, Function, index)->localsBegin, last);
    CORE_ARRAY_AT(&_functions, Function, index)->lastLine = last;
    CORE_ARRAY_AT(&_functions, Function, index)->localsEnd = _locals.count;
    _function = -1;
}

/* Declarators separated by ',' up to ';' (consumed), a body, or `end`. */
void IDECAnalysis::declaration(size_t &p, Context context, size_t end)
{
    bool       isTypedef = false, first = true;
    Specifiers s;

    s.first = p;
    s.end = p;
    s.base = core_str_make(NULL, 0);
    while (p < end) {
        Declarator d;
        size_t     start = p;
        int        def = -1;
        _declaration = s.first;
        isTypedef = isTypedef || isKeyword(p, "typedef");
        declarator(p, end, &d);
        if (first) {
            s.end = d.name >= 0 ? d.lead : p;
            s.base = d.base;
            first = false;
        }
        if (d.name >= 0) {
            def = declare(d, s, context, isTypedef);
        }
        if (p >= end) {
            return;
        }
        if (isOp(p, ',')) {
            p++;
            continue;
        }
        if (isOp(p, ';')) {
            p++;
            return;
        }
        if (isOp(p, '{') && d.function && def >= 0 && !isTypedef && _function < 0) {
            functionBody(p, d, def);
            return;
        }
        if (isOp(p, '{') && d.name < 0) {   /* extern "C" { ... } */
            p++;
            scope(p, context);
            return;
        }
        if (isOp(p, ':') && d.function && def >= 0 && _function < 0) {
            /* Class::Class() : a(1) {} */
            while (p < end && !isOp(p, '{') && !isOp(p, ';')) {
                p++;
            }
            if (isOp(p, '{')) {
                functionBody(p, d, def);
            }
            return;
        }
        if (p == start) {
            p++;   /* always go forward */
        }
        return;
    }
}

/* Whether a declaration starts at `p` (see the header). */
bool IDECAnalysis::startsDeclaration(size_t p, Context context) const
{
    size_t q;
    if (p >= _tokens.count) {
        return false;
    }
    if (isDeclarationWord(p)) {
        return true;
    }
    if (!isName(p) || at(p).kind == UI_TOKEN_FUNCTION) {
        return false;
    }
    if (isType(p)) {
        return true;
    }
    for (q = p + 1; isOp(q, '*') || isOp(q, '&'); q++) {
    }
    if (isName(q) && (q == p + 1 || isOp(q + 1, ';') || isOp(q + 1, ',') || isOp(q + 1, '=') ||
                      isOp(q + 1, '[') || isOp(q + 1, '(') || isOp(q + 1, ')'))) {
        return true;
    }
    return context == FILE_SCOPE && !isOp(p + 1, '(');
}

/* An expression or a statement that is no declaration: to its ';', or to
 * a '{' or '}' that starts or ends a block (not consumed). */
void IDECAnalysis::skipStatement(size_t &p)
{
    size_t first = p;
    int    depth = 0;
    for (; p < _tokens.count; p++) {
        if (depth == 0 && p != first && (isOp(p, '{') || isOp(p, '}'))) {
            return;
        }
        if (depth == 0 && isOp(p, ';')) {
            p++;
            return;
        }
        if (isOp(p, '(') || isOp(p, '[')) {
            depth++;
        } else if ((isOp(p, ')') || isOp(p, ']')) && depth > 0) {
            depth--;
        }
    }
}

void IDECAnalysis::statement(size_t &p, Context context)
{
    if (isKeyword(p, "namespace")) {
        while (p < _tokens.count && !isOp(p, '{') && !isOp(p, ';')) {
            p++;
        }
        p++;
        if (p <= _tokens.count && isOp(p - 1, '{')) {
            scope(p, FILE_SCOPE);
        }
        return;
    }
    if (context == MEMBER_SCOPE && at(p).kind == UI_TOKEN_KEYWORD && isOp(p + 1, ':')) {
        p += 2;   /* public: */
        return;
    }
    if (core_str_eq_cstr(text(p), "using")) {   /* using std::FILE; declares nothing new */
        skipStatement(p);
        return;
    }
    if (isKeyword(p, "for") && isOp(p + 1, '(')) {   /* for (int i = 0; ...) */
        size_t close = matching(p + 1), q = p + 2;
        if (startsDeclaration(q, BLOCK_SCOPE)) {
            declaration(q, context, close);
        }
        p = close < _tokens.count ? close + 1 : close;
        return;
    }
    if (startsDeclaration(p, context)) {
        size_t start = p;
        declaration(p, context, _tokens.count);
        if (p == start) {
            p++;
        }
        return;
    }
    skipStatement(p);
}

/* Statements and blocks up to the '}' that closes this scope (consumed);
 * returns that brace's line. */
int IDECAnalysis::scope(size_t &p, Context context)
{
    while (p < _tokens.count) {
        if (isOp(p, '}')) {
            return at(p++).line;
        }
        if (isOp(p, '{')) {
            size_t mark = _locals.count;
            int    last;
            p++;
            last = scope(p, BLOCK_SCOPE);
            closeLocals(mark, last);
            continue;
        }
        if (isOp(p, ';')) {
            p++;
            continue;
        }
        statement(p, context);
    }
    return _tokens.count > 0 ? at(_tokens.count - 1).line : 0;
}

/* ---- Analysis and answers ------------------------------------------------ */

void IDECAnalysis::analyze(const CoreStr *lines, int count, const char *file,
                           IDEHeaders *headers)
{
    size_t p = 0;

    core_array_clear(&_tokens);
    core_array_clear(&_functions);
    core_array_clear(&_locals);
    core_array_clear(&_members);
    core_array_clear(&_docs);
    core_array_clear(&_typeNames);
    core_array_clear(&_includedIndexes);
    core_arena_reset(&_scratch);
    _index.clear();
    _index.setPath(file);
    _own.clear();
    _included.clear();
    _includes.clear();
    _function = -1;
    _struct = -1;
    _anonymous = 0;

    tokenize(lines, count);
    if (headers && file && file[0]) {
        headers->collect(file, _includes, _lexer, &_included, &_includedIndexes);
    }
    _included.seal();
    while (p < _tokens.count) {
        scope(p, FILE_SCOPE);   /* a stray '}' ends it: go on */
    }
    _own.seal();
    _index.seal();
    core_array_clear(&_tokens);    /* they point into the lines */
    core_array_clear(&_typeNames);
    core_array_clear(&_docs);
    core_arena_reset(&_scratch);
}

void IDECAnalysis::takeIndex(IDEFileIndex *out)
{
    out->swap(_index);
    _index.clear();
    _index.seal();
}

int IDECAnalysis::functionAt(int line) const
{
    size_t lo = 0, hi = _functions.count;
    while (lo < hi) {   /* the last function starting at or before `line` */
        size_t mid = (lo + hi) / 2;
        if (CORE_ARRAY_AT(&_functions, Function, mid)->firstLine <= line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo > 0 && CORE_ARRAY_AT(&_functions, Function, lo - 1)->lastLine >= line) {
        return (int)(lo - 1);
    }
    return -1;
}

void IDECAnalysis::localsAt(int line, CoreArray *out) const
{
    int    f = functionAt(line);
    size_t i;
    if (f < 0) {
        return;
    }
    const Function *fn = CORE_ARRAY_AT(&_functions, Function, (size_t)f);
    for (i = fn->localsEnd; i > fn->localsBegin; i--) {   /* the nearest first */
        int                  def = *CORE_ARRAY_AT(&_locals, int, i - 1);
        const IDEDefinition &d = _index.at(def);
        if (d.from <= line && line <= d.to) {
            core_array_append(out, &def);
        }
    }
}

int IDECAnalysis::functionDef(int function) const
{
    return CORE_ARRAY_AT(&_functions, Function, (size_t)function)->def;
}

UITokenKind IDECAnalysis::nameKind(int line, CoreStr name, UITokenKind guess) const
{
    int         f = functionAt(line);
    size_t      lo, hi, i;
    UITokenKind kind;

    if (f >= 0) {
        const Function      *fn = CORE_ARRAY_AT(&_functions, Function, (size_t)f);
        const IDEDefinition *best = NULL;
        for (i = fn->localsBegin; i < fn->localsEnd; i++) {
            const IDEDefinition &d = _index.at(*CORE_ARRAY_AT(&_locals, int, i));
            if (d.from <= line && line <= d.to && d.nameLength == name.len &&
                memcmp(d.name, name.ptr, name.len) == 0 && (!best || d.from >= best->from)) {
                best = &d;
            }
        }
        if (best) {
            return best->kind;
        }
    }
    lo = 0;
    hi = _members.count;
    while (lo < hi) {   /* the first member declared on `line` or after */
        size_t mid = (lo + hi) / 2;
        if (_index.at(*CORE_ARRAY_AT(&_members, int, mid)).line < line) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    for (i = lo; i < _members.count; i++) {
        const IDEDefinition &d = _index.at(*CORE_ARRAY_AT(&_members, int, i));
        if (d.line != line) {
            break;
        }
        if (d.nameLength == name.len && memcmp(d.name, name.ptr, name.len) == 0) {
            return UI_TOKEN_FIELD;
        }
    }
    if (_own.find(name, &kind) || _included.find(name, &kind)) {
        return kind;
    }
    return guess;
}

