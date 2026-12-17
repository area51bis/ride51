#include "ide/lang/IDEAssist.h"

#include "core/path.h"
#include "ide/lang/IDEDocImage.h"
#include "ide/lang/IDEHeaders.h"
#include "ui/text/UINameMatch.h"

#include <stdio.h>
#include <string.h>

enum {
    MAX_DEPTH = 8,    /* typedefs and base classes followed */
    MAX_LINKS = 16,   /* names in a chain such as a.b->c */
    RANK_LOCAL = 0,
    RANK_MEMBER = 1,
    RANK_OWN = 2,
    RANK_INCLUDED = 3,
    RANK_KEYWORD = 4
};

/* A name in a chain ("player" in "game.player->x"). */
struct IDEAssist::Link {
    CoreStr name;
};

/* ---- The line's tokens --------------------------------------------------- */

static CoreStr tokenText(const IDEAssistPoint &at, int k)
{
    return core_str_make(at.text.ptr + at.tokens[k].start, (size_t)at.tokens[k].length);
}

static bool isOpToken(const IDEAssistPoint &at, int k, const char *op)
{
    return k >= 0 && k < at.tokenCount && at.tokens[k].kind == UI_TOKEN_OPERATOR &&
           core_str_eq_cstr(tokenText(at, k), op);
}

/* A name (or "this"), not a keyword, number, string or comment; `starts`: the characters
 * besides a name's that start one in the language (an assembler's ".loop", "%define"). */
static bool isWordToken(const IDEAssistPoint &at, int k, const char *starts)
{
    UITokenKind kind;
    char        first;
    if (k < 0 || k >= at.tokenCount || at.tokens[k].length == 0) {
        return false;
    }
    kind = at.tokens[k].kind;
    if (kind == UI_TOKEN_KEYWORD) {
        return core_str_eq_cstr(tokenText(at, k), "this");
    }
    first = at.text.ptr[at.tokens[k].start];
    return kind != UI_TOKEN_NUMBER && kind != UI_TOKEN_STRING && kind != UI_TOKEN_COMMENT &&
           kind != UI_TOKEN_OPERATOR && kind != UI_TOKEN_ESCAPE &&
           kind != UI_TOKEN_PREPROCESSOR &&
           (UINameMatch::isNameByte(first) || (starts != NULL && strchr(starts, first))) &&
           !(first >= '0' && first <= '9');
}

/* A word token's name: a label's without the ':' that declares it ("start:"). */
static CoreStr nameText(const IDEAssistPoint &at, int k)
{
    CoreStr name = tokenText(at, k);
    if (at.tokens[k].kind == UI_TOKEN_LABEL && name.len > 1 && name.ptr[name.len - 1] == ':') {
        name.len--;
    }
    return name;
}

/* The last token that ends at or before byte `column`, or -1. */
static int lastBefore(const IDEAssistPoint &at, int column)
{
    int k = -1, i;
    for (i = 0; i < at.tokenCount && at.tokens[i].start + at.tokens[i].length <= column; i++) {
        k = i;
    }
    return k;
}

/* "::" made of the tokens k - 1 and k. */
static bool isScopeOp(const IDEAssistPoint &at, int k)
{
    return isOpToken(at, k, ":") && isOpToken(at, k - 1, ":") &&
           at.tokens[k - 1].start + 1 == at.tokens[k].start;
}

static void pushRef(CoreArray *out, const IDEFileIndex &index, int def)
{
    size_t       i;
    IDESymbolRef r;
    for (i = 0; i < out->count; i++) {
        const IDESymbolRef *o = CORE_ARRAY_AT(out, IDESymbolRef, i);
        if (o->index == &index && o->def == def) {
            return;
        }
    }
    r.index = &index;
    r.def = def;
    core_array_append(out, &r);
}

static CoreStr nameOf(const IDEDefinition &d)
{
    return core_str_make(d.name, d.nameLength);
}

/* ---- Types and members --------------------------------------------------- */

/* The type with a body that `typeName` names, through typedefs. */
bool IDEAssist::typeOf(CoreStr typeName, IDESymbolRef *out, int depth) const
{
    int i, k, first, n;
    if (typeName.len == 0 || depth > MAX_DEPTH) {
        return false;
    }
    for (i = 0; i < indexCount(); i++) {
        const IDEFileIndex &ix = indexAt(i);
        n = ix.named(typeName, &first);
        for (k = 0; k < n; k++) {
            const IDEDefinition &d = ix.at(ix.byName(first + k));
            if (d.kind == UI_TOKEN_TYPE && d.body) {
                out->index = &ix;
                out->def = ix.byName(first + k);
                return true;
            }
        }
    }
    for (i = 0; i < indexCount(); i++) {
        const IDEFileIndex &ix = indexAt(i);
        n = ix.named(typeName, &first);
        for (k = 0; k < n; k++) {
            const IDEDefinition &d = ix.at(ix.byName(first + k));
            CoreStr              target = core_str_from_cstr(d.typeName);
            if (d.kind == UI_TOKEN_TYPE && !d.body && target.len > 0 &&
                !core_str_eq(target, typeName)) {
                return typeOf(target, out, depth + 1);
            }
        }
    }
    return false;
}

/* The members of `type` named `name` (all when empty), those of its
 * bases after; with a name, also the methods' bodies outside the class. */
void IDEAssist::members(const IDESymbolRef &type, CoreStr name, CoreArray *out,
                         int depth) const
{
    const IDEFileIndex &ix = *type.index;
    const char         *b = type->bases;
    int                 i, k, first, n;

    for (i = 0; i < ix.count(); i++) {
        const IDEDefinition &d = ix.at(i);
        if (d.parent == type.def && (name.len == 0 || core_str_eq(nameOf(d), name))) {
            pushRef(out, ix, i);
        }
    }
    for (i = 0; name.len > 0 && i < indexCount(); i++) {
        const IDEFileIndex &other = indexAt(i);
        n = other.named(name, &first);
        for (k = 0; k < n; k++) {
            const IDEDefinition &d = other.at(other.byName(first + k));
            if (d.parent < 0 && core_str_eq_cstr(nameOf(*type), d.scope)) {
                pushRef(out, other, other.byName(first + k));
            }
        }
    }
    while (*b && depth < MAX_DEPTH) {
        const char  *comma = strchr(b, ',');
        size_t       len = comma ? (size_t)(comma - b) : strlen(b);
        IDESymbolRef base;
        if (typeOf(core_str_make(b, len), &base, depth + 1)) {
            members(base, name, out, depth + 1);
        }
        b += len + (comma != NULL);
    }
}

/* The class of the method whose body holds `line`. */
bool IDEAssist::methodClass(int line, IDESymbolRef *type) const
{
    int f = _a.functionAt(line);
    if (f < 0) {
        return false;
    }
    return typeOf(core_str_from_cstr(_a.index().at(_a.functionDef(f)).scope), type, 0);
}

/* The declaration of `name` at (`line`, `column`) itself, or -1. */
static int declaredAt(const IDEFileIndex &own, CoreStr name, int line, int column)
{
    int first, n = own.named(name, &first), k;
    for (k = 0; k < n; k++) {
        const IDEDefinition &d = own.at(own.byName(first + k));
        if (d.line == line && d.column == column) {
            return own.byName(first + k);
        }
    }
    return -1;
}

/* What `name` refers to on `line` (see the header). At its declaration
 * (`column`), that one first: a local alone, a member with the other
 * declarations of that member, anything else with the others of its
 * name. */
void IDEAssist::named(CoreStr name, int line, int column, CoreArray *out) const
{
    const IDEFileIndex &own = _a.index();
    IDESymbolRef        cls;
    size_t              before, j;
    int                 first, n, k, i, pass, here = declaredAt(own, name, line, column);

    if (here >= 0) {
        const IDEDefinition &d = own.at(here);
        pushRef(out, own, here);
        if (d.kind == UI_TOKEN_LOCAL || d.kind == UI_TOKEN_PARAMETER) {
            return;
        }
        cls.index = &own;
        cls.def = d.parent;
        if (d.parent >= 0 || typeOf(core_str_from_cstr(d.scope), &cls, 0)) {
            members(cls, name, out, 0);
            return;
        }
    } else {
        CoreArray locals;
        before = out->count;
        core_array_init(&locals, sizeof(int));
        _a.localsAt(line, &locals);
        for (j = 0; j < locals.count; j++) {
            int def = *CORE_ARRAY_AT(&locals, int, j);
            if (core_str_eq(nameOf(own.at(def)), name)) {
                pushRef(out, own, def);
                break;
            }
        }
        core_array_fini(&locals);
        if (out->count == before && methodClass(line, &cls)) {
            members(cls, name, out, 0);
        }
        if (out->count > before) {
            return;   /* a local or a member hides the rest */
        }
    }
    for (pass = 0; pass < 2; pass++) {   /* bodies first, then declarations */
        for (i = 0; i < indexCount(); i++) {
            const IDEFileIndex &ix = indexAt(i);
            n = ix.named(name, &first);
            for (k = 0; k < n; k++) {
                const IDEDefinition &d = ix.at(ix.byName(first + k));
                if (!d.isLocal() && d.parent < 0 && !d.scope[0] && d.body == (pass == 0)) {
                    pushRef(out, ix, ix.byName(first + k));
                }
            }
        }
    }
}

/* The type of the chain `links` ("game", "player" for game.player->). */
bool IDEAssist::chainType(const IDEAssistPoint &at, const Link *links, int count,
                           IDESymbolRef *type) const
{
    CoreArray found;
    bool      ok = true;
    int       i;

    core_array_init(&found, sizeof(IDESymbolRef));
    if (core_str_eq_cstr(links[0].name, "this")) {
        ok = methodClass(at.line, type);
    } else {
        named(links[0].name, at.line, -1, &found);
        if (found.count == 0) {
            ok = false;
        } else {
            const IDESymbolRef *r = CORE_ARRAY_AT(&found, IDESymbolRef, 0);
            ok = (*r)->kind == UI_TOKEN_TYPE ? typeOf(nameOf(**r), type, 0)
                                             : typeOf(core_str_from_cstr((*r)->typeName), type, 0);
        }
    }
    for (i = 1; ok && i < count; i++) {
        core_array_clear(&found);
        members(*type, links[i].name, &found, 0);
        ok = found.count > 0 &&
             typeOf(core_str_from_cstr((*CORE_ARRAY_AT(&found, IDESymbolRef, 0))->typeName), type,
                    0);
    }
    core_array_fini(&found);
    return ok;
}

/* Whether the word starting at byte `word` follows '.', "->" or "::";
 * then `found` tells whether the type before it is known (`type`). */
bool IDEAssist::memberContext(const IDEAssistPoint &at, int word, IDESymbolRef *type,
                               bool *found) const
{
    Link links[MAX_LINKS];
    int  k = lastBefore(at, word), count = 0, i;

    if (isScopeOp(at, k)) {
        k -= 2;
    } else if (isOpToken(at, k, ".") || isOpToken(at, k, "->")) {
        k--;
    } else {
        return false;
    }
    *found = false;
    for (;;) {
        while (isOpToken(at, k, ")") || isOpToken(at, k, "]")) {   /* f(...) a[...] */
            int depth = 0;
            for (; k >= 0; k--) {
                depth += isOpToken(at, k, ")") || isOpToken(at, k, "]")   ? 1
                       : isOpToken(at, k, "(") || isOpToken(at, k, "[") ? -1
                                                                          : 0;
                if (depth == 0) {
                    break;
                }
            }
            k--;
        }
        if (!isWordToken(at, k, starts()) || count == MAX_LINKS) {
            return true;
        }
        links[count++].name = tokenText(at, k);
        k--;
        if (isOpToken(at, k, ".") || isOpToken(at, k, "->")) {
            k--;
        } else if (isScopeOp(at, k)) {
            k -= 2;
        } else {
            break;
        }
    }
    for (i = 0; i < count / 2; i++) {   /* left to right */
        Link l = links[i];
        links[i] = links[count - 1 - i];
        links[count - 1 - i] = l;
    }
    *found = chainType(at, links, count, type);
    return true;
}

/* ---- Answers ------------------------------------------------------------- */

void IDEAssist::declarationsAt(const IDEAssistPoint &at, CoreArray *out) const
{
    IDESymbolRef type;
    bool         found;
    int          k;

    for (k = 0; k < at.tokenCount; k++) {
        const UIToken &t = at.tokens[k];
        if (t.start <= at.column && at.column <= t.start + t.length &&
            isWordToken(at, k, starts())) {
            break;
        }
    }
    if (k == at.tokenCount) {
        return;
    }
    if (memberContext(at, at.tokens[k].start, &type, &found)) {
        if (found) {
            members(type, tokenText(at, k), out, 0);
        }
        return;
    }
    named(nameText(at, k), at.line, at.tokens[k].start, out);
}

bool IDEAssist::describeAt(const IDEAssistPoint &at, UITooltipContent *out) const
{
    CoreArray refs;
    bool      any;
    core_array_init(&refs, sizeof(IDESymbolRef));
    declarationsAt(at, &refs);
    any = refs.count > 0;
    if (any) {
        describe(CORE_ARRAY_DATA(&refs, IDESymbolRef), (int)refs.count, out);
    }
    core_array_fini(&refs);
    return any;
}

/* The '(' of the call the cursor is in, and the ',' before the cursor at
 * its depth; -1 when there is none (a ';' or a brace comes first). */
static int openCall(const IDEAssistPoint &at, int *commas)
{
    int k, depth = 0;
    *commas = 0;
    for (k = lastBefore(at, at.column); k >= 0; k--) {
        if (isOpToken(at, k, ")") || isOpToken(at, k, "]")) {
            depth++;
        } else if (isOpToken(at, k, "(") || isOpToken(at, k, "[")) {
            if (depth == 0) {
                return isOpToken(at, k, "(") ? k : -1;
            }
            depth--;
        } else if (depth == 0 && isOpToken(at, k, ",")) {
            ++*commas;
        } else if (isOpToken(at, k, ";") || isOpToken(at, k, "{") || isOpToken(at, k, "}")) {
            return -1;
        }
    }
    return -1;
}

/* Bytes [*begin, *end) of `label` that hold parameter `index` of the
 * parameters `params` it contains; false when there is no such one. */
bool IDEAssist::parameterRange(const char *label, const char *params, int index, int *begin,
                               int *end)
{
    const char *p = strstr(label, params), *start;
    int         depth = 0, n = 0;

    if (!p || params[0] != '(') {
        return false;
    }
    start = ++p;
    for (; *p; p++) {
        bool last = depth == 0 && (*p == ',' || *p == ')');
        if (last) {
            const char *a = start, *b = p;
            while (a < b && *a == ' ') {
                a++;
            }
            while (b > a && b[-1] == ' ') {
                b--;
            }
            bool variadic = b - a == 3 && memcmp(a, "...", 3) == 0;
            if ((n == index || (variadic && index > n)) && b > a &&
                !(b - a == 4 && memcmp(a, "void", 4) == 0)) {
                *begin = (int)(a - label);
                *end = (int)(b - label);
                return true;
            }
            if (*p == ')') {
                return false;
            }
            n++;
            start = p + 1;
        } else if (*p == '(' || *p == '[') {
            depth++;
        } else if (*p == ')' || *p == ']') {
            depth--;
        }
    }
    return false;
}

bool IDEAssist::callAt(const IDEAssistPoint &at, CoreStr *name, int *commas, int *open) const
{
    int paren = openCall(at, commas);
    if (paren < 0 || !isWordToken(at, paren - 1, starts())) {
        return false;
    }
    *name = tokenText(at, paren - 1);
    *open = at.tokens[paren].start;
    return true;
}

bool IDEAssist::signatureAt(const IDEAssistPoint &at, UITooltipContent *out, int *open) const
{
    CoreArray    refs;
    IDESymbolRef type;
    CoreStr      called;
    bool         found, member;
    int          commas, k, paren = openCall(at, &commas), name = paren - 1;

    if (!callAt(at, &called, &commas, open)) {
        return false;
    }
    core_array_init(&refs, sizeof(IDESymbolRef));
    member = memberContext(at, at.tokens[name].start, &type, &found);
    if (member && found) {
        members(type, tokenText(at, name), &refs, 0);
    } else if (!member) {
        named(tokenText(at, name), at.line, -1, &refs);
    }
    found = false;
    for (k = 0; k < (int)refs.count && !found; k++) {
        const IDESymbolRef  *r = CORE_ARRAY_AT(&refs, IDESymbolRef, (size_t)k);
        const IDEDefinition &d = **r;
        if ((d.kind == UI_TOKEN_FUNCTION || d.kind == UI_TOKEN_MACRO) && d.params[0]) {
            CoreStrBuf label;
            int        b, e;
            core_strbuf_init(&label);
            if (d.kind == UI_TOKEN_MACRO) {   /* NAME(a, b), not the whole #define */
                core_strbuf_append_cstr(&label, d.name);
                core_strbuf_append_cstr(&label, d.params);
            } else {
                core_strbuf_append_cstr(&label, d.signature);
            }
            out->clear();
            out->code.set(core_strbuf_cstr(&label));
            if (parameterRange(out->code.cStr(), d.params, commas, &b, &e)) {
                out->emBegin = b;
                out->emEnd = e;
            }
            core_strbuf_fini(&label);
            found = true;
        }
    }
    core_array_fini(&refs);
    return found;
}

/* What a declaration is, in words, by kind. */
static const char *kindWords(const IDEDefinition &d)
{
    switch (d.kind) {
    case UI_TOKEN_TYPE:      return "Type";
    case UI_TOKEN_FUNCTION:  return d.scope[0] ? "Method of " : "Function";
    case UI_TOKEN_MACRO:     return "Macro";
    case UI_TOKEN_CONSTANT:  return "Constant";
    case UI_TOKEN_GLOBAL:    return "Global variable";
    case UI_TOKEN_FIELD:     return "Member";
    case UI_TOKEN_PARAMETER: return "Parameter";
    case UI_TOKEN_LOCAL:     return "Local variable";
    case UI_TOKEN_LABEL:     return d.scope[0] ? "Local label of " : "Label";
    default:                 return "Name";
    }
}

void IDEAssist::describe(const IDESymbolRef *refs, int count, UITooltipContent *out)
{
    const IDEDefinition &d = *refs[0];
    const UIString      &path = refs[0].index->path();
    CoreStrBuf           where;
    int                  i;

    out->clear();
    out->code.set(d.signature[0] ? d.signature : d.name);
    for (i = 0; i < count; i++) {
        if (refs[i]->doc[0]) {   /* its image under the text */
            CoreStrBuf text;
            core_strbuf_init(&text);
            ideDocSplitImage(refs[i]->doc, &text, &out->image);
            out->text.set(core_strbuf_cstr(&text));
            core_strbuf_fini(&text);
            break;
        }
    }
    core_strbuf_init(&where);
    core_strbuf_append_cstr(&where, kindWords(d));
    if ((d.kind == UI_TOKEN_FUNCTION || d.kind == UI_TOKEN_LABEL) && d.scope[0]) {
        core_strbuf_append_cstr(&where, d.scope);
    } else if (d.parent >= 0 && !refs[0].index->at(d.parent).unnamed()) {
        core_strbuf_append_fmt(&where, " of %s", refs[0].index->at(d.parent).name);
    } else if (d.kind == UI_TOKEN_CONSTANT && d.detail[0]) {
        core_strbuf_append_fmt(&where, " of %s", d.detail);
    }
    if (path.empty()) {
        core_strbuf_append_fmt(&where, ", line %d", d.line + 1);
    } else {
        CoreStr name = core_path_filename(core_str_from_cstr(path.cStr()));
        core_strbuf_append_fmt(&where, " in %.*s:%d", (int)name.len, name.ptr, d.line + 1);
    }
    out->footer.set(core_strbuf_cstr(&where));
    core_strbuf_fini(&where);
}

/* ---- Completion ---------------------------------------------------------- */

void IDEAssist::addCandidate(const IDESymbolRef &ref, const IDEAssistPoint &at, int rank,
                              UICompletions *out) const
{
    const IDEDefinition &d = *ref;
    CoreStr              params = core_str_from_cstr(d.params);
    bool callable = (d.kind == UI_TOKEN_FUNCTION || d.kind == UI_TOKEN_MACRO) && params.len > 0;
    size_t     end = (size_t)at.column;
    CoreStrBuf insert;
    int        caret = -1;
    bool       parenFollows;

    if (d.unnamed()) {
        return;   /* a type without a tag */
    }
    while (end < at.text.len && UINameMatch::isNameByte(at.text.ptr[end])) {
        end++;   /* the rest of the word, which Tab replaces */
    }
    parenFollows = end < at.text.len && at.text.ptr[end] == '(';
    core_strbuf_init(&insert);
    if (callable && !parenFollows) {
        bool none = core_str_eq_cstr(params, "()") || core_str_eq_cstr(params, "(void)");
        core_strbuf_append_str(&insert, nameOf(d));
        core_strbuf_append_cstr(&insert, "()");
        caret = none ? (int)insert.len : (int)d.nameLength + 1;
    }
    out->add(nameOf(d), callable ? params : core_str_make(NULL, 0),
             core_str_from_cstr(d.detail), core_strbuf_view(&insert), caret, d.kind, rank);
    core_strbuf_fini(&insert);
}

void IDEAssist::addKeywords(UICompletions *out) const
{
    const IDELexerSpec &spec = _a.lexer().spec();
    size_t              s, w;
    for (s = 0; s < spec.keywordSets; s++) {
        const IDEKeywords &set = spec.keywords[s];
        for (w = 0; w < set.count; w++) {
            CoreStr none = core_str_make(NULL, 0);
            out->add(core_str_from_cstr(set.words[w]), none, none, none, -1, set.kind,
                     RANK_KEYWORD);
        }
    }
}

void IDEAssist::complete(const IDEAssistPoint &at, UICompletions *out) const
{
    int          start = CORE_MIN(at.column, (int)at.text.len), i, k;
    IDESymbolRef type;
    bool         found;
    CoreArray    refs;

    while (start > 0 && UINameMatch::isNameByte(at.text.ptr[start - 1])) {
        start--;
    }
    if (start > 0 && starts() != NULL && strchr(starts(), at.text.ptr[start - 1])) {
        start--;   /* ".lo": an assembler's local label */
    }
    out->clear();
    out->setStart(start);
    if (start < at.column && at.text.ptr[start] >= '0' && at.text.ptr[start] <= '9') {
        return;   /* a number */
    }
    for (k = 0; k < at.tokenCount; k++) {
        const UIToken &t = at.tokens[k];
        if (t.start < at.column && at.column <= t.start + t.length &&
            (t.kind == UI_TOKEN_COMMENT || t.kind == UI_TOKEN_STRING ||
             t.kind == UI_TOKEN_ESCAPE)) {
            return;
        }
    }
    core_array_init(&refs, sizeof(IDESymbolRef));
    if (memberContext(at, start, &type, &found)) {
        if (found) {
            members(type, core_str_make(NULL, 0), &refs, 0);
        }
        for (k = 0; k < (int)refs.count; k++) {
            addCandidate(*CORE_ARRAY_AT(&refs, IDESymbolRef, k), at, RANK_LOCAL, out);
        }
    } else {
        CoreArray locals;
        core_array_init(&locals, sizeof(int));
        _a.localsAt(at.line, &locals);
        for (k = 0; k < (int)locals.count; k++) {
            IDESymbolRef r;
            r.index = &_a.index();
            r.def = *CORE_ARRAY_AT(&locals, int, k);
            addCandidate(r, at, RANK_LOCAL, out);
        }
        core_array_fini(&locals);
        if (methodClass(at.line, &type)) {
            members(type, core_str_make(NULL, 0), &refs, 0);
            for (k = 0; k < (int)refs.count; k++) {
                addCandidate(*CORE_ARRAY_AT(&refs, IDESymbolRef, k), at, RANK_MEMBER, out);
            }
        }
        for (i = 0; i < indexCount(); i++) {
            const IDEFileIndex &ix = indexAt(i);
            for (k = 0; k < ix.count(); k++) {
                const IDEDefinition &d = ix.at(k);
                IDESymbolRef         r;
                if (d.kind == UI_TOKEN_LOCAL || d.kind == UI_TOKEN_PARAMETER || d.parent >= 0 ||
                    d.scope[0]) {
                    continue;
                }
                r.index = &ix;
                r.def = k;
                addCandidate(r, at, i == 0 ? RANK_OWN : RANK_INCLUDED, out);
            }
        }
        addKeywords(out);
    }
    core_array_fini(&refs);
    out->finish();
}

/* ---- Any indexed analysis --------------------------------------------------------- */

void IDEIndexedAnalysis::complete(const IDEAssistPoint &at, UICompletions *out) const
{
    IDEAssist(*this).complete(at, out);
}

void IDEIndexedAnalysis::declarationsAt(const IDEAssistPoint &at, CoreArray *out) const
{
    IDEAssist(*this).declarationsAt(at, out);
}

bool IDEIndexedAnalysis::describeAt(const IDEAssistPoint &at, UITooltipContent *out) const
{
    return IDEAssist(*this).describeAt(at, out);
}

bool IDEIndexedAnalysis::signatureAt(const IDEAssistPoint &at, UITooltipContent *out,
                                     int *open) const
{
    return IDEAssist(*this).signatureAt(at, out, open);
}

bool IDEIndexedAnalysis::callAt(const IDEAssistPoint &at, CoreStr *name, int *commas,
                                int *open) const
{
    return IDEAssist(*this).callAt(at, name, commas, open);
}

void IDEIndexedAnalysis::definitionsElsewhere(CoreStr name, const char *file,
                                              IDEHeaders *headers, CoreArray *out) const
{
    if (headers != NULL && file != NULL && file[0] != '\0') {
        headers->definitions(file, name, lexer(), out);
    }
}

void IDEIndexedAnalysis::projectIndexes(const char *file, IDEHeaders *headers, bool withFile,
                                        CoreArray *out) const
{
    if (headers != NULL && file != NULL && file[0] != '\0') {
        headers->indexes(file, lexer(), withFile, out);
    }
}

/* ---- Includes ------------------------------------------------------------- */

/* Whether `word` is one of `words`, ignoring case and a '#' or '%' before it. */
static bool isIncludeWord(CoreStr word, const char *const *words)
{
    while (word.len > 0 && (word.ptr[0] == '#' || word.ptr[0] == '%' || word.ptr[0] == ' ')) {
        word = core_str_make(word.ptr + 1, word.len - 1);
    }
    for (; *words != NULL; words++) {
        if (core_str_eq_nocase(word, core_str_from_cstr(*words))) {
            return true;
        }
    }
    return false;
}

bool IDEDocumentAnalysis::includeWritten(const IDEAssistPoint &at, bool anywhere,
                                         UIString *written) const
{
    const IDEIncludeSyntax *syntax = includeSyntax();
    int                     k, directive = -1;
    if (syntax == NULL) {
        return false;
    }
    for (k = 0; k < at.tokenCount && directive < 0; k++) {
        if (at.tokens[k].kind != UI_TOKEN_COMMENT &&
            isIncludeWord(tokenText(at, k), syntax->words)) {
            directive = k;
        }
    }
    if (directive < 0 || (!anywhere && at.column < at.tokens[directive].start)) {
        return false;
    }
    /* the name: the string after it, else the word after it (up to a blank or a comment) */
    size_t from = (size_t)(at.tokens[directive].start + at.tokens[directive].length), to;
    for (k = directive + 1; k < at.tokenCount && at.tokens[k].kind != UI_TOKEN_STRING &&
                            at.tokens[k].kind != UI_TOKEN_COMMENT;
         k++) {
    }
    if (k < at.tokenCount && at.tokens[k].kind == UI_TOKEN_STRING) {
        from = (size_t)at.tokens[k].start;
        to = from + (size_t)at.tokens[k].length;
    } else {
        size_t end = k < at.tokenCount ? (size_t)at.tokens[k].start : at.text.len;
        while (from < end && (at.text.ptr[from] == ' ' || at.text.ptr[from] == '\t')) {
            from++;
        }
        for (to = from; to < end && at.text.ptr[to] != ' ' && at.text.ptr[to] != '\t'; to++) {
        }
    }
    if (to <= from || (!anywhere && (size_t)at.column > to)) {
        return false;
    }
    /* as C writes it: "name" or <name>, with the language's extension when it has none */
    CoreStrBuf text;
    CoreStr    name = core_str_make(at.text.ptr + from, to - from);
    char       open = name.ptr[0] == '<' ? '<' : '"';
    if (name.ptr[0] == '"' || name.ptr[0] == '<' || name.ptr[0] == '\'') {
        name = core_str_make(name.ptr + 1, name.len >= 2 ? name.len - 2 : 0);
    }
    core_strbuf_init(&text);
    core_strbuf_append_char(&text, open);
    core_strbuf_append_str(&text, name);
    if (syntax->extension != NULL &&
        memchr(core_path_filename(name).ptr, '.', core_path_filename(name).len) == NULL) {
        core_strbuf_append_cstr(&text, syntax->extension);
    }
    core_strbuf_append_char(&text, open == '<' ? '>' : '"');
    written->set(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    return name.len > 0;
}

bool IDEDocumentAnalysis::includeAt(const IDEAssistPoint &at, const char *file,
                                    const IDEHeaders *headers, UIString *path) const
{
    UIString written;
    if (!includeWritten(at, false, &written)) {
        return false;
    }
    if (headers != NULL) {
        return headers->find(file, written.cStr(), path);
    }
    IDEHeaders none;
    return none.find(file, written.cStr(), path);
}
