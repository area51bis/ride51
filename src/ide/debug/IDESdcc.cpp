/*
 * ide/debug/IDESdcc.cpp - SDCC's CDB file (IDESdcc.h).
 */
#include "ide/debug/IDESdcc.h"

#include "core/array.h"
#include "core/str.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

enum {
    BANK_BITS = 14,      /* a bank of banked code: 16 KB */
    MOST_DECLARATORS = 16,
    POINTER_SIZE = 2,    /* the SM83's and the Z80's */
    LONGEST = 4          /* bytes of the longest instruction (the Z80's; the SM83's: 3) */
};

/* The text from *at up to `stop` (or the end); *at past `stop`. */
CoreStr until(CoreStr text, size_t *at, char stop)
{
    size_t start = *at;
    while (*at < text.len && text.ptr[*at] != stop) {
        (*at)++;
    }
    CoreStr part = core_str_make(text.ptr + start, *at - start);
    if (*at < text.len) {
        (*at)++;
    }
    return part;
}

bool same(CoreStr a, CoreStr b)
{
    return a.len == b.len && memcmp(a.ptr, b.ptr, a.len) == 0;
}

bool startsWith(CoreStr text, const char *prefix)
{
    size_t n = strlen(prefix);
    return text.len >= n && memcmp(text.ptr, prefix, n) == 0;
}

unsigned long number(CoreStr text, int base)
{
    char buf[24];
    size_t n = text.len < sizeof(buf) - 1 ? text.len : sizeof(buf) - 1;
    memcpy(buf, text.ptr, n);
    buf[n] = '\0';
    return strtoul(buf, NULL, base);
}

/* A struct of a module (T:): its fields' text, made a type once. */
struct StructDef {
    CoreStr module, name, fields;
    int     type;
};

/* A variable to take once the addresses are known (S: of a global or a file's static). */
struct Pending {
    CoreStr module;     /* a static's; empty: a global */
    CoreStr name, chain;
};

/* An address of L:: a global's or a function's (module empty), a static's. */
struct Placed {
    CoreStr  module, name;
    uint64_t value;
    bool     end;       /* L:X...: a function's last instruction */
};

struct Line {
    CoreStr  file;
    int      line;
    uint64_t value;
};

/* A struct's field as read, before its struct takes it. */
struct Field {
    CoreStr  name;
    int      type;
    unsigned offset, bits, from;
};

struct TypeKey {
    const char *key;
    int         type;
};

int byValue(const void *a, const void *b)
{
    const Line *x = (const Line *)a, *y = (const Line *)b;
    if (x->value != y->value) {
        return x->value < y->value ? -1 : 1;
    }
    return x->line < y->line ? -1 : x->line > y->line;
}

struct Reader {
    IDESymbols   &s;
    IDEVariables &v;
    IDEBankSpace  banks;
    CoreArray     structs;   /* StructDef */
    CoreArray     pending;   /* Pending */
    CoreArray     placed;    /* Placed */
    CoreArray     lines;     /* Line */
    CoreArray     keys;      /* TypeKey */

    explicit Reader(IDESymbols &symbols)
        : s(symbols), v(symbols.variables()), banks(symbols.codeBankSpace(BANK_BITS, true))
    {
        core_array_init(&structs, sizeof(StructDef));
        core_array_init(&pending, sizeof(Pending));
        core_array_init(&placed, sizeof(Placed));
        core_array_init(&lines, sizeof(Line));
        core_array_init(&keys, sizeof(TypeKey));
    }

    ~Reader()
    {
        core_array_fini(&structs);
        core_array_fini(&pending);
        core_array_fini(&placed);
        core_array_fini(&lines);
        core_array_fini(&keys);
    }

    /* An address of the CDB in the target: above FFFFh a bank's (false: one it has not). */
    bool place(uint64_t value, RdpAddress *out) const
    {
        memset(out, 0, sizeof(*out));
        out->offset = value & 0xFFFFu;
        if (value <= 0xFFFFu) {
            return true;
        }
        if (banks.space < 0) {
            return false;
        }
        *out = banks.place((uint32_t)(value >> 16), value & 0xFFFFu);
        return true;
    }

    /* ---- Records ---- */

    /* S: a global's or a file's static (not a function, not in a register or the stack). */
    void variable(CoreStr body)
    {
        size_t  at = 0;
        Pending p;
        if (body.len < 2 || (body.ptr[0] != 'G' && body.ptr[0] != 'F')) {
            return;   /* (L: a function's) */
        }
        p.module = body.ptr[0] == 'F' ? until(core_str_make(body.ptr + 1, body.len - 1), &at, '$')
                                      : core_str_make("", 0);
        at += 1 + (body.ptr[0] == 'G');
        p.name = until(body, &at, '$');
        until(body, &at, '(');
        p.chain = until(body, &at, ')');
        char space = at + 1 < body.len ? body.ptr[at + 1] : 'R';   /* past ',' */
        size_t decl = 0;
        until(p.chain, &decl, '}');
        if (space == 'R' || space == 'B' ||
            startsWith(core_str_make(p.chain.ptr + decl, p.chain.len - decl), "DF")) {
            return;   /* (in a register, on the stack, or a function) */
        }
        *(Pending *)core_array_push(&pending) = p;
    }

    /* T:F<module>$name[...] */
    void structure(CoreStr body)
    {
        size_t    at = 1;
        StructDef d;
        if (body.len < 2 || body.ptr[0] != 'F') {
            return;
        }
        d.module = until(body, &at, '$');
        d.name = until(body, &at, '[');
        d.fields = core_str_make(body.ptr + at, body.len - at);
        d.type = -1;
        *(StructDef *)core_array_push(&structs) = d;
    }

    /* L:...:ADDRESS */
    void linked(CoreStr body)
    {
        const char *colon = NULL;
        size_t      i, at = 0;
        for (i = body.len; i > 0 && colon == NULL; i--) {
            if (body.ptr[i - 1] == ':') {
                colon = body.ptr + i - 1;
            }
        }
        if (colon == NULL || body.len < 2) {
            return;
        }
        CoreStr  what = core_str_make(body.ptr, (size_t)(colon - body.ptr));
        uint64_t value = number(core_str_make(colon + 1, body.len - (size_t)(colon - body.ptr)
                                                             - 1), 16);
        if (startsWith(what, "C$")) {
            Line l;
            at = 2;
            l.file = until(what, &at, '$');
            l.line = (int)number(until(what, &at, '$'), 10);
            l.value = value;
            *(Line *)core_array_push(&lines) = l;
            return;
        }
        Placed p;
        p.end = what.ptr[0] == 'X';
        at = p.end ? 1 : 0;
        if (at < what.len && what.ptr[at] == 'G' && at + 1 < what.len && what.ptr[at + 1] == '$') {
            p.module = core_str_make("", 0);
            at += 2;
        } else if (at < what.len && what.ptr[at] == 'F') {
            at++;
            p.module = until(what, &at, '$');
        } else {
            return;   /* (A$: SDCC's assembler; L: a function's statics) */
        }
        p.name = until(what, &at, '$');
        p.value = value;
        *(Placed *)core_array_push(&placed) = p;
    }

    void record(CoreStr line)
    {
        if (line.len < 2 || line.ptr[1] != ':') {
            return;
        }
        CoreStr body = core_str_make(line.ptr + 2, line.len - 2);
        switch (line.ptr[0]) {
        case 'S': variable(body); break;
        case 'T': structure(body); break;
        case 'L': linked(body); break;
        default: break;
        }
    }

    /* ---- Types ---- */

    int base(const char *name, IDETypeKind kind, unsigned size, bool isSigned)
    {
        IDEType t;
        memset(&t, 0, sizeof(t));
        t.kind = kind;
        t.name = name;
        t.size = size;
        t.isSigned = isSigned;
        t.element = -1;
        return v.addType(t);
    }

    /* The struct `name` of `of` (another module's when its own has none). */
    StructDef *structNamed(CoreStr name, CoreStr of)
    {
        StructDef *found = NULL;
        for (size_t i = 0; i < structs.count; i++) {
            StructDef *d = CORE_ARRAY_AT(&structs, StructDef, i);
            if (same(d->name, name) && (found == NULL || same(d->module, of))) {
                found = d;
            }
        }
        return found;
    }

    int structType(CoreStr name, CoreStr of, unsigned size)
    {
        StructDef *d = structNamed(name, of);
        char       text[160];
        if (d == NULL) {
            return base("struct", IDE_TYPE_STRUCT, size, false);
        }
        if (d->type >= 0) {
            return d->type;
        }
        snprintf(text, sizeof(text), "struct %.*s", (int)name.len, name.ptr);
        d->type = base(v.keep(text, strlen(text)), IDE_TYPE_STRUCT, size, false);
        int self = d->type;
        CoreStr fields = d->fields, own = d->module;
        /* the fields' types first (they may add types and fields of their own), then the
         * fields, one after the other */
        CoreArray made;
        core_array_init(&made, sizeof(Field));
        size_t at = 0;
        while (at < fields.len && fields.ptr[at] == '(') {
            Field *f = (Field *)core_array_push(&made);
            at += 2;                                      /* "({" */
            f->offset = (unsigned)number(until(fields, &at, '}'), 10);
            until(fields, &at, '$');                      /* "S:S" */
            f->name = until(fields, &at, '$');
            until(fields, &at, '(');
            f->type = typeOf(until(fields, &at, ')'), own, &f->bits, &f->from);
            until(fields, &at, ')');                      /* ",Z,0,0)" */
        }
        v.membersOf(self);
        for (size_t i = 0; i < made.count; i++) {
            const Field *f = CORE_ARRAY_AT(&made, Field, i);
            v.addField(v.keep(f->name.ptr, f->name.len), f->type, f->offset, f->bits, f->from);
        }
        core_array_fini(&made);
        return self;
    }

    /* The type of chain "{size}DECL,...,BASE:SIGN" in module `of`; a bit field's bits and
     * their offset in *bits and *from (0, 0: none). */
    int typeOf(CoreStr chain, CoreStr of, unsigned *bits, unsigned *from)
    {
        char key[200];
        *bits = *from = 0;
        size_t past = 0;
        until(chain, &past, '}');
        CoreStr after = core_str_make(chain.ptr + past, chain.len - past);
        if (startsWith(after, "SB")) {   /* SB<offset>$<width>: a bit field (no declarators) */
            size_t b = 2;
            *from = (unsigned)number(until(after, &b, '$'), 10);
            *bits = (unsigned)number(until(after, &b, ':'), 10);
        }
        snprintf(key, sizeof(key), "%.*s|%.*s", (int)chain.len, chain.ptr, (int)of.len, of.ptr);
        for (size_t i = 0; i < keys.count; i++) {
            const TypeKey *k = CORE_ARRAY_AT(&keys, TypeKey, i);
            if (strcmp(k->key, key) == 0) {
                return k->type;
            }
        }
        size_t  at = 1;
        unsigned size = (unsigned)number(until(chain, &at, '}'), 10);
        CoreStr  items[MOST_DECLARATORS];
        unsigned n = 0;
        CoreStr  rest = core_str_make(chain.ptr + at, chain.len - at);
        size_t   colon = rest.len;
        while (colon > 0 && rest.ptr[colon - 1] != ':') {
            colon--;
        }
        bool isSigned = colon > 0 && colon < rest.len && rest.ptr[colon] == 'S';
        CoreStr list = core_str_make(rest.ptr, colon > 0 ? colon - 1 : rest.len);
        at = 0;
        while (at < list.len && n < MOST_DECLARATORS) {
            items[n++] = until(list, &at, ',');
        }
        int type = n > 0 ? baseOf(items[n - 1], of, size, isSigned, n) : -1;
        /* the declarators, the innermost (last) first */
        for (unsigned d = n > 0 ? n - 1 : 0; d > 0 && type >= 0; d--) {
            CoreStr  item = items[d - 1];
            IDEType  t;
            memset(&t, 0, sizeof(t));
            t.name = "";
            t.element = type;
            if (startsWith(item, "DA")) {
                CoreStr count = core_str_make(item.ptr + 2, item.len - 3);
                t.kind = IDE_TYPE_ARRAY;
                t.count = (unsigned)number(count, 10);
                t.size = t.count * v.type(type).size;
            } else if (startsWith(item, "DF")) {
                t.kind = IDE_TYPE_VOID;
                t.name = "function";
            } else {
                t.kind = IDE_TYPE_POINTER;
                t.size = POINTER_SIZE;
            }
            type = v.addType(t);
        }
        TypeKey k;
        k.key = v.keep(key, strlen(key));
        k.type = type;
        *(TypeKey *)core_array_push(&keys) = k;
        return type;
    }

    /* The base of a chain; `size` is the whole chain's: the base's when it is alone. */
    int baseOf(CoreStr item, CoreStr of, unsigned size, bool isSigned, unsigned items)
    {
        static const struct {
            const char *code;
            IDETypeKind kind;
            unsigned    size;
            const char *name, *unsignedName;
        } BASES[] = {
            { "SC", IDE_TYPE_CHAR, 1, "char", "unsigned char" },
            { "SS", IDE_TYPE_INTEGER, 2, "short", "unsigned short" },
            { "SI", IDE_TYPE_INTEGER, 2, "int", "unsigned int" },
            { "SL", IDE_TYPE_INTEGER, 4, "long", "unsigned long" },
            { "SF", IDE_TYPE_FLOAT, 4, "float", "float" },
            { "SV", IDE_TYPE_VOID, 0, "void", "void" },
        };
        if (startsWith(item, "ST")) {
            return structType(core_str_make(item.ptr + 2, item.len - 2), of,
                              items == 1 ? size : 0);
        }
        if (startsWith(item, "SB")) {   /* a bit field: an int of the chain's size */
            return base(isSigned ? "int" : "unsigned int", IDE_TYPE_INTEGER,
                        size != 0 ? size : 1u, isSigned);
        }
        for (size_t i = 0; i < CORE_ARRAY_COUNT(BASES); i++) {
            if (item.len == 2 && memcmp(item.ptr, BASES[i].code, 2) == 0) {
                return base(isSigned ? BASES[i].name : BASES[i].unsignedName, BASES[i].kind,
                            items == 1 && size != 0 ? size : BASES[i].size,
                            isSigned && BASES[i].kind != IDE_TYPE_FLOAT);
            }
        }
        return base("", IDE_TYPE_INTEGER, items == 1 ? size : 1u, isSigned);
    }

    /* ---- What the records make ---- */

    const Placed *find(CoreStr name, CoreStr of, bool end) const
    {
        for (size_t i = 0; i < placed.count; i++) {
            const Placed *p = CORE_ARRAY_AT(&placed, Placed, i);
            if (p->end == end && same(p->name, name) && same(p->module, of)) {
                return p;
            }
        }
        return NULL;
    }

    void names()
    {
        for (size_t i = 0; i < placed.count; i++) {
            const Placed *p = CORE_ARRAY_AT(&placed, Placed, i);
            RdpAddress    a;
            if (!p->end && place(p->value, &a)) {
                s.add(p->name.ptr, p->name.len, a);
            }
        }
    }

    /* The first address above `from` something starts at (a line, a name), or ~0. */
    uint64_t nextStart(uint64_t from) const
    {
        uint64_t next = ~(uint64_t)0;
        for (size_t i = 0; i < lines.count; i++) {
            uint64_t at = CORE_ARRAY_AT(&lines, Line, i)->value;
            next = at > from && at < next ? at : next;
        }
        for (size_t i = 0; i < placed.count; i++) {
            const Placed *p = CORE_ARRAY_AT(&placed, Placed, i);
            next = !p->end && p->value > from && p->value < next ? p->value : next;
        }
        return next;
    }

    /* Where the code from `from` ends: where the next thing starts, but past a function's
     * last instruction (L:X: where it is, not its length) at most the longest one. */
    uint64_t endOf(uint64_t from) const
    {
        uint64_t next = nextStart(from), last = ~(uint64_t)0;
        for (size_t i = 0; i < placed.count; i++) {
            const Placed *p = CORE_ARRAY_AT(&placed, Placed, i);
            last = p->end && p->value >= from && p->value < next && p->value < last ? p->value
                                                                                    : last;
        }
        if (last != ~(uint64_t)0) {
            return next < last + LONGEST ? next : last + LONGEST;
        }
        return next != ~(uint64_t)0 ? next : from + 1;
    }

    void sourceLines()
    {
        qsort(lines.data, lines.count, sizeof(Line), byValue);
        for (size_t i = 0; i < lines.count; i++) {
            const Line *l = CORE_ARRAY_AT(&lines, Line, i);
            if (i + 1 < lines.count && CORE_ARRAY_AT(&lines, Line, i + 1)->value == l->value &&
                same(CORE_ARRAY_AT(&lines, Line, i + 1)->file, l->file)) {
                continue;   /* the last line at one address holds its code */
            }
            RdpAddress a;
            if (place(l->value, &a)) {
                uint64_t end = endOf(l->value);
                s.addLine(s.addFile(l->file.ptr, l->file.len), l->line, a,
                          a.offset + (end - l->value));
            }
        }
    }

    void functions()
    {
        for (size_t i = 0; i < placed.count; i++) {
            const Placed *p = CORE_ARRAY_AT(&placed, Placed, i);
            const Placed *last = p->end ? NULL : find(p->name, p->module, true);
            RdpAddress    a;
            if (last != NULL && place(p->value, &a)) {
                v.addScope(v.keep(p->name.ptr, p->name.len), a,
                           a.offset + (endOf(last->value) - p->value));
            }
        }
    }

    void globals()
    {
        for (size_t i = 0; i < pending.count; i++) {
            const Pending *p = CORE_ARRAY_AT(&pending, Pending, i);
            const Placed  *at = find(p->name, p->module, false);
            IDEVariable    var;
            if (at == NULL) {
                continue;   /* (declared, not defined here: extern) */
            }
            memset(&var, 0, sizeof(var));
            unsigned bits, from;
            var.name = v.keep(p->name.ptr, p->name.len);
            var.type = typeOf(p->chain, p->module, &bits, &from);
            var.where = IDE_IN_MEMORY;
            if (var.type >= 0 && place(at->value, &var.at)) {
                v.addGlobal(var);
            }
        }
    }
};

} // namespace

bool ideReadSdccCdb(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    const char *text = (const char *)data;
    size_t      at = 0;
    CoreStr     line;
    Reader      r(s);
    bool        modules = false;
    while (core_str_next_line(text, size, &at, &line)) {
        line = core_str_trim(line);
        modules = modules || (line.len > 2 && line.ptr[0] == 'M' && line.ptr[1] == ':');
        r.record(line);
    }
    if (!modules) {
        why->set("not a CDB file of SDCC");
        return false;
    }
    s.variables().setLanguage(IDE_LANGUAGE_C);
    r.names();
    r.sourceLines();
    r.functions();
    r.globals();
    return true;
}
