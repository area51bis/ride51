/*
 * ide/debug/IDEZ88dk.cpp - z88dk's map and z80asm's listings (see IDEZ88dk.h).
 */
#include "ide/debug/IDEZ88dk.h"

#include "core/alloc.h"
#include "core/array.h"
#include "core/str.h"

#include <stdlib.h>
#include <string.h>

/* Where the 64 KB a map's value is in end (a bank's, D-110): a line or a function runs
 * to the next one or name at most up to there. */
static uint64_t bankEnd(uint64_t value)
{
    return (value | 0xFFFFu) + 1u;
}

/* ---- Text ------------------------------------------------------------------- */

static int hexDigit(char c)
{
    return c >= '0' && c <= '9' ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* `text`, all hexadecimal digits (at least one), as a number. */
static bool hexNumber(CoreStr text, uint64_t *out)
{
    uint64_t v = 0;
    if (text.len == 0 || text.len > 16) {
        return false;
    }
    for (size_t i = 0; i < text.len; i++) {
        int d = hexDigit(text.ptr[i]);
        if (d < 0) {
            return false;
        }
        v = v << 4 | (uint64_t)d;
    }
    *out = v;
    return true;
}

/* `text`, all decimal digits (at least one), as a number. */
static bool decimalNumber(CoreStr text, long *out)
{
    long v = 0;
    if (text.len == 0 || text.len > 9) {
        return false;
    }
    for (size_t i = 0; i < text.len; i++) {
        if (text.ptr[i] < '0' || text.ptr[i] > '9') {
            return false;
        }
        v = v * 10 + (text.ptr[i] - '0');
    }
    *out = v;
    return true;
}

void ideZ80asmLineName(const char *file, size_t length, int line, UIString *out)
{
    static const char HEX[] = "0123456789abcdef";
    CoreStrBuf name;
    core_strbuf_init(&name);
    core_strbuf_append_fmt(&name, "__ASM_LINE_%d_", line);
    for (size_t i = 0; i < length; i++) {   /* z80asm's own encoding of the file's name */
        unsigned char c = (unsigned char)file[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            core_strbuf_append_char(&name, (char)c);
        } else {
            core_strbuf_append_char(&name, '_');
            core_strbuf_append_char(&name, HEX[c >> 4]);
            core_strbuf_append_char(&name, HEX[c & 15]);
        }
    }
    out->set(core_strbuf_cstr(&name), name.len);
    core_strbuf_fini(&name);
}

/* ---- The map ------------------------------------------------------------------ */

/* z88dk's banked sections (its crt's BANK_n, D-110) are at their bank's number << 16 plus
 * the CPU's address, the bank 16 KB of the target's banks (the 128K's, a cartridge's ROM);
 * the CPC's number is its RAM configuration (C4h-C7h: banks 4-7; C0h: the CPU's 64 KB). */
static const struct {
    const char *platform, *space;
    unsigned    plain;   /* the number of the CPU's own memory */
} BANKED[] = {
    { "zx", "bank", 0x00 }, { "cpc", "bank", 0xC0 }, { "msx", "rom", 0x00 },
    { "sms", "rom", 0x00 },
};

enum { BANK_BITS = 14 };

/* Where a value of the map is in the target. */
struct Banks {
    IDEBankSpace space;
    unsigned     plain;

    explicit Banks(const IDESymbols &s)
    {
        const RdpDescription *d = s.target();
        size_t                i;
        space.space = -1;
        space.pageBits = BANK_BITS;
        space.offsetBits = 0;
        plain = 0;
        for (i = 0; d != NULL && d->platform != NULL && i < CORE_ARRAY_COUNT(BANKED); i++) {
            if (strcmp(d->platform, BANKED[i].platform) == 0) {
                space = s.bankSpace(BANKED[i].space, BANK_BITS);
                plain = BANKED[i].plain;
            }
        }
    }

    /* False for a bank the target has not. */
    bool place(uint64_t value, RdpAddress *out) const
    {
        uint64_t high = value >> 16;
        if (value <= 0xFFFFu || high == plain) {
            memset(out, 0, sizeof(*out));
            out->offset = value & 0xFFFFu;
            return true;
        }
        if (space.space < 0 || high < plain) {
            return false;
        }
        *out = space.place((uint32_t)(high - plain), value & 0xFFFFu);
        return true;
    }
};

/* A line of the map: its name, value, kind, section and the place it was defined. */
struct MapEntry {
    CoreStr  name;
    uint64_t value;
    CoreStr  kind;
    CoreStr  module;
    CoreStr  section;
    CoreStr  place;
};

/* "NAME = $VALUE ; kind, scope, , module, section, file:line"; false for other lines. */
static bool mapEntry(CoreStr line, MapEntry *e)
{
    const char *eq = (const char *)memchr(line.ptr, '=', line.len);
    const char *semi = (const char *)memchr(line.ptr, ';', line.len);
    CoreStr     fields[6];
    size_t      start, i;
    int         n = 0;
    if (eq == NULL || semi == NULL || semi < eq) {
        return false;
    }
    e->name = core_str_trim(core_str_make(line.ptr, (size_t)(eq - line.ptr)));
    CoreStr value = core_str_trim(core_str_make(eq + 1, (size_t)(semi - eq - 1)));
    if (e->name.len == 0 || value.len < 2 || value.ptr[0] != '$' ||
        !hexNumber(core_str_make(value.ptr + 1, value.len - 1), &e->value)) {
        return false;
    }
    start = (size_t)(semi + 1 - line.ptr);
    for (i = start; i <= line.len && n < 6; i++) {   /* the place: the rest */
        if (i == line.len || (line.ptr[i] == ',' && n < 5)) {
            fields[n++] = core_str_trim(core_str_make(line.ptr + start, i - start));
            start = i + 1;
        }
    }
    if (n < 6) {
        return false;
    }
    e->kind = fields[0];
    e->module = fields[3];
    e->section = fields[4];
    e->place = fields[5];
    return true;
}

/* A C line: its address, file and line, the module it is in, and its function and level
 * (sccz80's: zsdcc names none). */
struct CLine {
    uint64_t at;
    int      file;
    int      line;
    int      module;
    int      function;   /* in the reader's list, or -1 */
    int      level;      /* 0: the function's own line ("{"); 1 and more: its body's */
    uint64_t end;
};

/* A name's address and the module it is in. */
struct MapName {
    uint64_t at;
    int      module;
};

static int compareCLines(const void *a, const void *b)
{
    const CLine *x = (const CLine *)a, *y = (const CLine *)b;
    if (x->at != y->at) {
        return x->at < y->at ? -1 : 1;
    }
    if (x->file != y->file) {
        return x->file < y->file ? -1 : 1;
    }
    return x->line < y->line ? -1 : x->line > y->line ? 1 : 0;
}

static int compareNames(const void *a, const void *b)
{
    const MapName *x = (const MapName *)a, *y = (const MapName *)b;
    return x->at < y->at ? -1 : x->at > y->at ? 1 : 0;
}

/* The place's parts: "src/main.c::main::1::3:14" (sccz80's C line: the file, the function,
 * its level and block, the line) or "src/main.c:14". */
struct Place {
    CoreStr file;
    long    line;
    CoreStr function;   /* empty when none */
    long    level;
};

static bool placeOf(CoreStr place, Place *out)
{
    size_t colon = place.len, i;
    for (i = place.len; i > 0; i--) {
        if (place.ptr[i - 1] == ':') {
            colon = i - 1;
            break;
        }
    }
    if (colon == place.len || !decimalNumber(core_str_make(place.ptr + colon + 1,
                                                           place.len - colon - 1), &out->line)) {
        return false;
    }
    out->file = core_str_make(place.ptr, colon);
    out->function = core_str_make(place.ptr, 0);
    out->level = 0;
    for (i = 0; i + 1 < colon; i++) {   /* the function's part: ::name::level::block */
        if (place.ptr[i] == ':' && place.ptr[i + 1] == ':') {
            CoreStr rest = core_str_make(place.ptr + i + 2, colon - i - 2);
            const char *sep = (const char *)memchr(rest.ptr, ':', rest.len);
            out->file.len = i;
            if (sep != NULL && sep + 1 < rest.ptr + rest.len && sep[1] == ':') {
                CoreStr level = core_str_make(sep + 2, rest.len - (size_t)(sep + 2 - rest.ptr));
                const char *end = (const char *)memchr(level.ptr, ':', level.len);
                out->function = core_str_make(rest.ptr, (size_t)(sep - rest.ptr));
                if (end != NULL) {
                    decimalNumber(core_str_make(level.ptr, (size_t)(end - level.ptr)),
                                  &out->level);
                }
            }
            break;
        }
    }
    return out->file.len > 0;
}

/* Where a line of `module` at `at` ends: the first name above it of another module (the
 * library's code; its own module's labels are inside its functions), or `limit`. */
static uint64_t endOf(const CoreArray *names, uint64_t at, int module, uint64_t limit)
{
    size_t low = 0, high = names->count;
    while (low < high) {
        size_t mid = (low + high) / 2;
        if (CORE_ARRAY_AT(names, MapName, mid)->at <= at) {
            low = mid + 1;
        } else {
            high = mid;
        }
    }
    for (; low < names->count; low++) {
        const MapName *n = CORE_ARRAY_AT(names, MapName, low);
        if (n->at >= limit) {
            break;
        }
        if (n->module != module) {
            return n->at;
        }
    }
    return limit;
}

/* sccz80's functions from their lines: from the first to the end of the last, the body from
 * the first line inside it (after the prologue, which sets up the frame). */
static void addFunctions(IDESymbols &s, const Banks &banks, const CoreArray *lines,
                         const UIStringList &functions)
{
    IDEVariables &v = s.variables();
    for (int f = 0; f < functions.count(); f++) {
        uint64_t low = 0, high = 0, body = 0;
        bool     any = false, inside = false;
        for (size_t i = 0; i < lines->count; i++) {
            const CLine *l = CORE_ARRAY_AT(lines, CLine, i);
            if (l->function != f || l->end == 0) {
                continue;
            }
            low = any && low < l->at ? low : l->at;
            high = any && high > l->end ? high : l->end;
            if (l->level > 0 && (!inside || l->at < body)) {
                body = l->at;
                inside = true;
            }
            any = true;
        }
        RdpAddress where;
        if (!any || !banks.place(low, &where)) {
            continue;
        }
        const char *name = v.keep(functions.at(f).cStr(), functions.at(f).length());
        int scope = v.addScope(name, where, where.offset + (high - low));
        v.editScope(scope).ready = inside && body > low ? (uint32_t)(body - low) : 0;
    }
}

/* ---- SDCC's CDB records (z88dk's -debug) ----------------------------------------------- */

/* A name of the map: what the CDB records' globals and functions are found by. */
struct NamedEntry {
    CoreStr  name;
    CoreStr  place;
    uint64_t at;
    int      module;
};

static int compareNamed(const void *a, const void *b)
{
    const NamedEntry *x = (const NamedEntry *)a, *y = (const NamedEntry *)b;
    size_t n = x->name.len < y->name.len ? x->name.len : y->name.len;
    int    c = memcmp(x->name.ptr, y->name.ptr, n);
    return c != 0 ? c : x->name.len < y->name.len ? -1 : x->name.len > y->name.len ? 1 : 0;
}

/* A record and the module it came with. */
struct CdbRecord {
    UIString text;
    int      module;
};

/* A local found before its function's scope is made. */
struct CdbLocal {
    UIString    function;
    IDEVariable v;
    UIString    chain;
    unsigned    size;
};

/* What the reader keeps while it reads the records. */
class CdbReader {
public:
    CdbReader(IDESymbols &s, const Banks &banks, const CoreArray *names, const CoreArray *lines,
              bool sccz80, uint64_t framePointer)
        : _v(s.variables()), _banks(banks), _names(names), _lines(lines),
          _sccz80(sccz80), _framePointer(framePointer)
    {
    }
    void read(const CoreArray *records);

private:
    IDEVariables     &_v;
    const Banks      &_banks;
    const CoreArray  *_names;    /* NamedEntry, sorted by name */
    const CoreArray  *_lines;    /* CLine */
    bool              _sccz80;   /* its frames: the chain in __debug_framepointer */
    uint64_t          _framePointer;
    UIStringList      _structNames, _typeKeys;
    CoreArray         _structTypes, _keyTypes;   /* int */

    const NamedEntry *named(const char *name, size_t length) const;
    int  structType(CoreStr name) const;
    int  typeOf(CoreStr chain, unsigned size);
    int  baseType(CoreStr spec, unsigned size);
    unsigned sizeOf(CoreStr chain) const;
    void readStruct(CoreStr record);
    void readVariable(CoreStr record, int module, CoreArray *locals);   /* CdbLocal * */
    void addFunction(const UIString &name, int module, const CoreArray *locals);
};

/* `text` decoded: z88dk writes each character that is not a letter as _xx (hex). */
static void decodeCdb(CoreStr text, UIString *out)
{
    CoreStrBuf d;
    core_strbuf_init(&d);
    for (size_t i = 0; i < text.len; i++) {
        int hi = i + 2 < text.len ? hexDigit(text.ptr[i + 1]) : -1;
        int lo = i + 2 < text.len ? hexDigit(text.ptr[i + 2]) : -1;
        if (text.ptr[i] == '_' && hi >= 0 && lo >= 0) {
            core_strbuf_append_char(&d, (char)(hi << 4 | lo));
            i += 2;
        } else {
            core_strbuf_append_char(&d, text.ptr[i]);
        }
    }
    out->set(core_strbuf_cstr(&d), d.len);
    core_strbuf_fini(&d);
}

/* The part of `text` from `from` up to `stop` (or the end); `from` moved past it. */
static CoreStr upTo(CoreStr text, size_t *from, char stop)
{
    size_t start = *from;
    while (*from < text.len && text.ptr[*from] != stop) {
        (*from)++;
    }
    CoreStr part = core_str_make(text.ptr + start, *from - start);
    if (*from < text.len) {
        (*from)++;
    }
    return part;
}

/* "({size}chain)" at *at: the size and the chain; *at moved past the ')'. */
static bool typeAt(CoreStr text, size_t *at, unsigned *size, CoreStr *chain)
{
    long n;
    if (*at + 2 >= text.len || text.ptr[*at] != '(' || text.ptr[*at + 1] != '{') {
        return false;
    }
    *at += 2;
    if (!decimalNumber(upTo(text, at, '}'), &n)) {
        return false;
    }
    *size = (unsigned)n;
    *chain = upTo(text, at, ')');
    return true;
}

const NamedEntry *CdbReader::named(const char *name, size_t length) const
{
    NamedEntry key;
    key.name = core_str_make(name, length);
    return (const NamedEntry *)bsearch(&key, _names->data, _names->count, sizeof(NamedEntry),
                                       compareNamed);
}

int CdbReader::structType(CoreStr name) const
{
    UIString text(name.ptr, name.len);
    int      i = _structNames.find(text.cStr());
    return i < 0 ? -1 : *CORE_ARRAY_AT(&_structTypes, int, (size_t)i);
}

/* The chain's first element ("DA6x", "DG", "SC:S"), and the rest after its ','. */
static CoreStr firstOf(CoreStr chain, CoreStr *rest)
{
    size_t at = 0;
    CoreStr first = upTo(chain, &at, ',');
    *rest = core_str_make(chain.ptr + at, chain.len - at);
    return first;
}

/* An element's count: "DA6x" 6 (the letter after it, x or d, says nothing more). */
static unsigned arrayCount(CoreStr element)
{
    long   n = 0;
    size_t end = 2;
    while (end < element.len && element.ptr[end] >= '0' && element.ptr[end] <= '9') {
        end++;
    }
    decimalNumber(core_str_make(element.ptr + 2, end - 2), &n);
    return (unsigned)n;
}

/* The bytes of a pointee's type (a chain whose size the record does not give). */
unsigned CdbReader::sizeOf(CoreStr chain) const
{
    CoreStr rest, first = firstOf(chain, &rest);
    if (core_str_starts_with(first, CORE_STR_LIT("DA"))) {
        return arrayCount(first) * sizeOf(rest);
    }
    if (core_str_starts_with(first, CORE_STR_LIT("DF"))) {
        return 0;
    }
    if (first.len > 0 && first.ptr[0] == 'D') {
        return 2;
    }
    static const struct {
        const char *spec;
        unsigned    size;
    } SIZES[] = { { "SC", 1 }, { "SS", 2 }, { "SI", 2 }, { "SL", 4 }, { "S6", 8 }, { "SV", 0 } };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(SIZES); i++) {
        if (core_str_starts_with(first, core_str_from_cstr(SIZES[i].spec))) {
            return SIZES[i].size;
        }
    }
    if (core_str_starts_with(first, CORE_STR_LIT("SF"))) {
        return _sccz80 ? 6 : 4;
    }
    if (core_str_starts_with(first, CORE_STR_LIT("ST"))) {
        const char *colon = (const char *)memchr(first.ptr, ':', first.len);
        int t = structType(core_str_make(first.ptr + 2,
                                         colon ? (size_t)(colon - first.ptr) - 2 : first.len - 2));
        return t >= 0 ? _v.type(t).size : 0;
    }
    return 0;
}

/* A specifier's type: "SI:S" int, "SC:U" unsigned char, "STship:S" struct ship. */
int CdbReader::baseType(CoreStr spec, unsigned size)
{
    static const struct {
        const char *spec;
        IDETypeKind kind;
        const char *name, *unsignedName;
    } SPECS[] = {
        { "SC", IDE_TYPE_CHAR, "char", "unsigned char" },
        { "SS", IDE_TYPE_INTEGER, "short", "unsigned short" },
        { "SI", IDE_TYPE_INTEGER, "int", "unsigned int" },
        { "SL", IDE_TYPE_INTEGER, "long", "unsigned long" },
        { "S6", IDE_TYPE_INTEGER, "long long", "unsigned long long" },
        { "SF", IDE_TYPE_FLOAT, "float", "float" },
        { "SV", IDE_TYPE_VOID, "void", "void" },
    };
    const char *colon = (const char *)memchr(spec.ptr, ':', spec.len);
    bool        isSigned = colon == NULL || colon[1] != 'U';
    if (core_str_starts_with(spec, CORE_STR_LIT("ST"))) {
        int t = structType(core_str_make(spec.ptr + 2,
                                         colon ? (size_t)(colon - spec.ptr) - 2 : spec.len - 2));
        if (t >= 0) {
            return t;
        }
    }
    IDEType t;
    memset(&t, 0, sizeof(t));
    t.kind = IDE_TYPE_INTEGER;
    t.name = "?";
    t.size = size;
    t.element = -1;
    for (size_t i = 0; i < CORE_ARRAY_COUNT(SPECS); i++) {
        if (core_str_starts_with(spec, core_str_from_cstr(SPECS[i].spec))) {
            t.kind = SPECS[i].kind;
            t.name = isSigned ? SPECS[i].name : SPECS[i].unsignedName;
            break;
        }
    }
    t.isSigned = isSigned && t.kind != IDE_TYPE_VOID;
    if (t.kind == IDE_TYPE_VOID) {
        t.size = 0;
    }
    return _v.addType(t);
}

/* The type of `chain` (`size` bytes in all), made once for each chain and size. */
int CdbReader::typeOf(CoreStr chain, unsigned size)
{
    CoreStrBuf key;
    core_strbuf_init(&key);
    core_strbuf_append_fmt(&key, "%u|", size);
    core_strbuf_append_str(&key, chain);
    int found = _typeKeys.find(core_strbuf_cstr(&key));
    if (found >= 0) {
        core_strbuf_fini(&key);
        return *CORE_ARRAY_AT(&_keyTypes, int, (size_t)found);
    }
    CoreStr rest, first = firstOf(chain, &rest);
    IDEType t;
    int     index;
    memset(&t, 0, sizeof(t));
    t.name = "";
    t.element = -1;
    if (core_str_starts_with(first, CORE_STR_LIT("DA"))) {
        /* an array: its elements share the size */
        t.kind = IDE_TYPE_ARRAY;
        t.count = arrayCount(first);
        t.size = size;
        t.element = typeOf(rest, t.count > 0 ? size / t.count : 0);
        index = _v.addType(t);
    } else if (core_str_starts_with(first, CORE_STR_LIT("DF"))) {
        /* a function: what a pointer to code points at */
        t.kind = IDE_TYPE_VOID;
        t.name = "function";
        index = _v.addType(t);
    } else if (first.len > 0 && first.ptr[0] == 'D') {   /* a pointer (generic, code...) */
        t.kind = IDE_TYPE_POINTER;
        t.size = 2;
        t.element = typeOf(rest, sizeOf(rest));
        index = _v.addType(t);
    } else {
        index = baseType(first, size);
    }
    _typeKeys.add(core_strbuf_cstr(&key));
    core_array_append(&_keyTypes, &index);
    core_strbuf_fini(&key);
    return index;
}

/* "T:Ffile$name[({offset}S:S$field$0_0$0({size}chain),Z,0,0)...]": a struct's fields. */
void CdbReader::readStruct(CoreStr record)
{
    size_t  at = 2;
    upTo(record, &at, '$');
    CoreStr name = upTo(record, &at, '[');
    int     type = structType(name), fields = 0;
    struct Field {
        CoreStr  name;
        int      type;
        unsigned offset;
    } list[64];
    unsigned end = 0;
    while (at < record.len && record.ptr[at] == '(' && fields < 64) {
        long     offset;
        unsigned size;
        CoreStr  chain;
        at += 2;   /* "({" */
        if (!decimalNumber(upTo(record, &at, '}'), &offset)) {
            return;
        }
        upTo(record, &at, '$');   /* "S:S" */
        list[fields].name = upTo(record, &at, '$');
        upTo(record, &at, '$');   /* level_block */
        upTo(record, &at, '(');   /* its number */
        at--;
        if (!typeAt(record, &at, &size, &chain)) {
            return;
        }
        list[fields].type = typeOf(chain, size);
        list[fields].offset = (unsigned)offset;
        end = end > (unsigned)offset + size ? end : (unsigned)offset + size;
        fields++;
        upTo(record, &at, ')');   /* ",Z,0,0)" */
    }
    _v.editType(type).size = end;
    _v.membersOf(type);
    for (int i = 0; i < fields; i++) {
        _v.addField(_v.keep(list[i].name.ptr, list[i].name.len), list[i].type, list[i].offset);
    }
}

/* "S:G$name$0_0$0({size}chain),space,stack,offset[,[regs]]": a global (G), a file's own (F),
 * or a function's parameter or local (Lfile.function), kept in `locals` until its function's
 * scope is made. */
void CdbReader::readVariable(CoreStr record, int module, CoreArray *locals)
{
    size_t   at = 2;
    CoreStr  scope = upTo(record, &at, '$'), name = upTo(record, &at, '$'), chain;
    unsigned size;
    upTo(record, &at, '$');   /* level_block */
    upTo(record, &at, '(');
    at--;
    if (scope.len == 0 || !typeAt(record, &at, &size, &chain) ||
        core_str_starts_with(chain, CORE_STR_LIT("DF"))) {
        return;   /* a function's own record (its prototype) */
    }
    at++;   /* ',' */
    CoreStr space = upTo(record, &at, ','), onStack = upTo(record, &at, ',');
    CoreStr offsetText = upTo(record, &at, ',');
    CoreStr regs = core_str_make(record.ptr + at, record.len - at);
    CORE_UNUSED(onStack);
    IDEVariable v;
    memset(&v, 0, sizeof(v));
    v.name = _v.keep(name.ptr, name.len);
    if (scope.ptr[0] != 'L') {   /* in memory: at its name's address, of the same module */
        CoreStrBuf label;
        core_strbuf_init(&label);
        core_strbuf_append_char(&label, '_');
        core_strbuf_append_str(&label, name);
        const NamedEntry *e = named(core_strbuf_cstr(&label), label.len);
        core_strbuf_fini(&label);
        if (e != NULL && e->module == module && _banks.place(e->at, &v.at)) {
            v.where = IDE_IN_MEMORY;
            v.type = typeOf(chain, size);
            _v.addGlobal(v);
        }
        return;
    }
    if (core_str_starts_with(name, CORE_STR_LIT("sloc"))) {
        return;   /* zsdcc's own spill places */
    }
    CdbLocal *l = new CdbLocal;
    core_array_append(locals, &l);
    l->chain.set(chain.ptr, chain.len);
    for (size_t i = scope.len; i > 1; i--) {   /* "Lsrc/main.c.main": after the last '.' */
        if (scope.ptr[i - 1] == '.') {
            l->function.set(scope.ptr + i, scope.len - i);
            break;
        }
    }
    l->size = size;
    l->v = v;
    long offset = 0;
    bool negative = offsetText.len > 0 && offsetText.ptr[0] == '-';
    decimalNumber(negative ? core_str_make(offsetText.ptr + 1, offsetText.len - 1) : offsetText,
                  &offset);
    if (core_str_eq_cstr(space, "B")) {   /* on the stack: from the frame */
        l->v.where = IDE_IN_FRAME;
        l->v.frameOffset = negative ? -offset : offset;
        l->v.parameter = !negative && offset > 0;
    } else if (core_str_eq_cstr(space, "R") && regs.len > 2) {   /* "[c,b]": low byte first */
        l->v.where = IDE_IN_REGISTER;
        l->v.reg = _v.keep(regs.ptr + 1, regs.len - 2);
    } else {
        l->v.gone = true;   /* "R" with no register: taken out */
    }
}

/* A function: from its name to the end of its last line before the next function of its
 * module, its body from the first line after the one it is declared on; its frame (sccz80's
 * chain in memory, zsdcc's IX when it has variables on the stack) and how to find its
 * caller; then its parameters and locals. */
void CdbReader::addFunction(const UIString &name, int module, const CoreArray *locals)
{
    CoreStrBuf label;
    core_strbuf_init(&label);
    core_strbuf_append_fmt(&label, "_%s", name.cStr());
    const NamedEntry *e = named(core_strbuf_cstr(&label), label.len);
    core_strbuf_fini(&label);
    if (e == NULL || e->module != module) {
        return;
    }
    uint64_t low = e->at, next = bankEnd(low), high = low, body = 0;
    Place    declared;
    long     declaredLine = placeOf(e->place, &declared) ? declared.line : 0;
    for (size_t i = 0; i < _names->count; i++) {   /* the next function of its module */
        const NamedEntry *n = CORE_ARRAY_AT(_names, NamedEntry, i);
        if (n->module == module && n->at > low && n->at < next && n->name.len > 1 &&
            n->name.ptr[0] == '_' && n->place.len > 0) {
            Place p;
            if (placeOf(n->place, &p) && p.line != declaredLine) {
                next = n->at;
            }
        }
    }
    bool found = false;
    for (size_t i = 0; i < _lines->count; i++) {
        const CLine *l = CORE_ARRAY_AT(_lines, CLine, i);
        if (l->end == 0 || l->module != module || l->at < low || l->at >= next) {
            continue;
        }
        high = l->end > high ? l->end : high;
        if (!found && l->line > declaredLine) {
            body = l->at;
            found = true;
        }
    }
    bool framed = _sccz80;
    for (size_t i = 0; i < locals->count && !framed; i++) {
        const CdbLocal *l = *CORE_ARRAY_AT(locals, CdbLocal *, i);
        framed = l->function.equals(name.cStr()) && l->v.where == IDE_IN_FRAME;
    }
    RdpAddress where;
    if (!_banks.place(low, &where)) {
        return;
    }
    int scope = _v.addScope(_v.keep(name.cStr(), name.length()), where,
                            where.offset + (high - low));
    IDEScope &f = _v.editScope(scope);
    f.ready = found && body > low ? (uint32_t)(body - low) : 0;
    if (framed) {
        uint32_t size = (uint32_t)(high - low);
        if (_sccz80) {
            f.frameInMemory = true;
            f.frameAt.offset = _framePointer;
        } else {
            f.frameRegister = "ix";
        }
        /* before the frame, and at the last return: the return address at SP; between: the
         * frame holds the caller's frame pointer, then the return address */
        IDEUnwind rows[3] = { { 0, f.ready, false, 0, -1 },
                              { f.ready, size > 0 ? size - 1 : 0, true, 2, 0 },
                              { size > 0 ? size - 1 : 0, size, false, 0, -1 } };
        for (int r = 0; r < 3; r++) {
            if (rows[r].high > rows[r].low) {
                _v.addUnwind(scope, rows[r]);
            }
        }
    }
    for (size_t i = 0; i < locals->count; i++) {   /* the parameters first */
        const CdbLocal *l = *CORE_ARRAY_AT(locals, CdbLocal *, i);
        if (l->function.equals(name.cStr()) && l->v.parameter) {
            IDEVariable v = l->v;
            v.type = typeOf(core_str_from_cstr(l->chain.cStr()), l->size);
            _v.addLocal(v);
        }
    }
    for (size_t i = 0; i < locals->count; i++) {
        const CdbLocal *l = *CORE_ARRAY_AT(locals, CdbLocal *, i);
        if (l->function.equals(name.cStr()) && !l->v.parameter) {
            IDEVariable v = l->v;
            v.type = typeOf(core_str_from_cstr(l->chain.cStr()), l->size);
            _v.addLocal(v);
        }
    }
}

void CdbReader::read(const CoreArray *records)
{
    CoreArray    locals;   /* CdbLocal * */
    UIStringList functions;
    CoreArray    functionModules;   /* int */
    size_t       i;
    core_array_init(&_structTypes, sizeof(int));
    core_array_init(&_keyTypes, sizeof(int));
    core_array_init(&locals, sizeof(CdbLocal *));
    core_array_init(&functionModules, sizeof(int));
    _v.setLanguage(IDE_LANGUAGE_C);
    for (i = 0; i < records->count; i++) {   /* every struct first: fields name them */
        const CdbRecord *r = *CORE_ARRAY_AT(records, CdbRecord *, i);
        CoreStr text = core_str_from_cstr(r->text.cStr());
        if (core_str_starts_with(text, CORE_STR_LIT("T:"))) {
            size_t at = 2;
            upTo(text, &at, '$');
            CoreStr  name = upTo(text, &at, '[');
            UIString key(name.ptr, name.len);
            if (_structNames.find(key.cStr()) < 0) {
                IDEType t;
                CoreStrBuf full;
                memset(&t, 0, sizeof(t));
                core_strbuf_init(&full);
                core_strbuf_append_cstr(&full, "struct ");
                core_strbuf_append_str(&full, name);
                t.kind = IDE_TYPE_STRUCT;
                t.name = _v.keep(core_strbuf_cstr(&full), full.len);
                t.element = -1;
                int index = _v.addType(t);
                _structNames.add(key.cStr());
                core_array_append(&_structTypes, &index);
                core_strbuf_fini(&full);
            }
        }
    }
    for (i = 0; i < records->count; i++) {
        const CdbRecord *r = *CORE_ARRAY_AT(records, CdbRecord *, i);
        CoreStr text = core_str_from_cstr(r->text.cStr());
        if (core_str_starts_with(text, CORE_STR_LIT("T:"))) {
            readStruct(text);
        } else if (core_str_starts_with(text, CORE_STR_LIT("S:"))) {
            readVariable(text, r->module, &locals);
        } else if (core_str_starts_with(text, CORE_STR_LIT("F:"))) {
            size_t   at = 2;
            upTo(text, &at, '$');
            CoreStr  name = upTo(text, &at, '$');
            UIString key(name.ptr, name.len);
            if (functions.find(key.cStr()) < 0) {
                functions.add(key.cStr());
                core_array_append(&functionModules, &r->module);
            }
        }
    }
    for (int f = 0; f < functions.count(); f++) {
        addFunction(functions.at(f), *CORE_ARRAY_AT(&functionModules, int, (size_t)f), &locals);
    }
    for (i = 0; i < locals.count; i++) {
        delete *CORE_ARRAY_AT(&locals, CdbLocal *, i);
    }
    core_array_fini(&locals);
    core_array_fini(&functionModules);
    core_array_fini(&_structTypes);
    core_array_fini(&_keyTypes);
}

bool ideReadZ88dkMap(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    CoreArray    lines, names;   /* CLine; MapName */
    UIStringList modules, functions;
    CoreStr      line;
    size_t       at = 0, entries = 0, i;

    CoreArray    named, records;   /* NamedEntry; CdbRecord * */
    Banks        banks(s);
    core_array_init(&lines, sizeof(CLine));
    core_array_init(&names, sizeof(MapName));
    core_array_init(&named, sizeof(NamedEntry));
    core_array_init(&records, sizeof(CdbRecord *));
    while (core_str_next_line((const char *)data, size, &at, &line)) {
        MapEntry e;
        if (!mapEntry(line, &e)) {
            continue;
        }
        entries++;
        UIString module(e.module.ptr, e.module.len);
        int      moduleIndex = modules.find(module.cStr());
        if (moduleIndex < 0) {
            moduleIndex = modules.add(module.cStr());
        }
        if (core_str_starts_with(e.name, CORE_STR_LIT("__CDBINFO__"))) {
            CdbRecord *r = new CdbRecord;
            core_array_append(&records, &r);
            decodeCdb(core_str_make(e.name.ptr + 11, e.name.len - 11), &r->text);
            r->module = moduleIndex;
            continue;
        }
        RdpAddress where;
        if (!core_str_eq_cstr(e.kind, "addr") || !banks.place(e.value, &where)) {
            continue;
        }
        if (core_str_starts_with(e.name, CORE_STR_LIT("__ASM_LINE_"))) {
            UIString name(e.name.ptr, e.name.len);
            s.addSection(name.cStr(), where);
        } else if (core_str_starts_with(e.name, CORE_STR_LIT("__C_LINE_"))) {
            Place place;
            if (e.section.len > 0 && placeOf(e.place, &place) && place.line > 0) {
                CLine l;
                memset(&l, 0, sizeof(l));
                l.at = e.value;
                l.file = s.addFile(place.file.ptr, place.file.len);
                l.line = (int)place.line;
                l.module = moduleIndex;
                l.function = -1;
                l.level = (int)place.level;
                if (place.function.len > 0) {
                    UIString function(place.function.ptr, place.function.len);
                    l.function = functions.find(function.cStr());
                    if (l.function < 0) {
                        l.function = functions.add(function.cStr());
                    }
                }
                core_array_append(&lines, &l);
            }
        } else {
            MapName    n;
            NamedEntry ne;
            n.at = e.value;
            n.module = moduleIndex;
            ne.name = e.name;
            ne.place = e.place;
            ne.at = e.value;
            ne.module = moduleIndex;
            s.add(e.name.ptr, e.name.len, where);
            core_array_append(&names, &n);
            core_array_append(&named, &ne);
        }
    }
    if (entries == 0) {
        why->set("not a z88dk map (no NAME = $VALUE ; ... lines)");
        core_array_fini(&lines);
        core_array_fini(&names);
        core_array_fini(&named);
        core_array_fini(&records);
        return false;
    }
    qsort(lines.data, lines.count, sizeof(CLine), compareCLines);
    qsort(names.data, names.count, sizeof(MapName), compareNames);
    for (i = 0; i < lines.count; i++) {
        CLine *l = CORE_ARRAY_AT(&lines, CLine, i);
        size_t next = i + 1;
        if (next < lines.count && CORE_ARRAY_AT(&lines, CLine, next)->at == l->at) {
            continue;   /* the last line at this address holds its code (end 0: none) */
        }
        uint64_t limit = bankEnd(l->at);
        if (next < lines.count && CORE_ARRAY_AT(&lines, CLine, next)->at < limit) {
            limit = CORE_ARRAY_AT(&lines, CLine, next)->at;
        }
        RdpAddress where;
        l->end = endOf(&names, l->at, l->module, limit);
        banks.place(l->at, &where);   /* (it was placed when read) */
        s.addLine(l->file, l->line, where, where.offset + (l->end - l->at));
    }
    s.variables().setLanguage(IDE_LANGUAGE_C);
    qsort(named.data, named.count, sizeof(NamedEntry), compareNamed);
    if (records.count > 0) {   /* the types, variables and functions */
        NamedEntry key;
        key.name = CORE_STR_LIT("__debug_framepointer");
        const NamedEntry *fp = (const NamedEntry *)bsearch(&key, named.data, named.count,
                                                           sizeof(NamedEntry), compareNamed);
        CdbReader cdb(s, banks, &named, &lines, fp != NULL, fp != NULL ? fp->at : 0);
        cdb.read(&records);
    } else {
        addFunctions(s, banks, &lines, functions);
    }
    for (i = 0; i < records.count; i++) {
        delete *CORE_ARRAY_AT(&records, CdbRecord *, i);
    }
    core_array_fini(&lines);
    core_array_fini(&names);
    core_array_fini(&named);
    core_array_fini(&records);
    return true;
}

/* ---- A listing ------------------------------------------------------------------- */

/* Columns of a listing's line: its number, the offset, the bytes, the text. */
enum { COLUMN_OFFSET = 8, COLUMN_BYTES = 14, COLUMN_TEXT = 30, OFFSET_DIGITS = 4 };

/* An instruction (or data) of the listing. */
struct ListedCode {
    int      file;
    int      line;
    int      section;
    uint32_t offset;
    uint32_t size;
};

/* A section of the listing: where its next byte goes, and where its offset 0 is. */
struct ListedSection {
    uint32_t   pc;
    bool       placed;
    RdpAddress base;
};

/* The section named in `text` by a SECTION directive, or an empty view. */
static CoreStr sectionDirective(CoreStr text)
{
    CoreStr t = core_str_trim(text);
    if (t.len <= 8 || !core_str_eq_nocase(core_str_make(t.ptr, 7), CORE_STR_LIT("section")) ||
        (t.ptr[7] != ' ' && t.ptr[7] != '\t')) {
        return core_str_make(t.ptr, 0);
    }
    CoreStr name = core_str_trim(core_str_make(t.ptr + 8, t.len - 8));
    size_t  end = 0;
    while (end < name.len && name.ptr[end] != ' ' && name.ptr[end] != '\t' &&
           name.ptr[end] != ';') {
        end++;
    }
    return core_str_make(name.ptr, end);
}

/* The bytes' column of a listing's line: how many bytes (hex pairs) it holds; -1 if none. */
static int bytesOf(CoreStr line)
{
    if (line.len <= COLUMN_BYTES) {
        return -1;
    }
    size_t end = line.len < (size_t)COLUMN_TEXT ? line.len : (size_t)COLUMN_TEXT, n = 0;
    CoreStr bytes = core_str_trim(core_str_make(line.ptr + COLUMN_BYTES, end - COLUMN_BYTES));
    for (n = 0; n < bytes.len && hexDigit(bytes.ptr[n]) >= 0; n++) {
    }
    return n == 0 || n != bytes.len || n % 2 != 0 ? -1 : (int)(n / 2);
}

bool ideReadZ80asmListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    CoreArray    codes, sections;   /* ListedCode, ListedSection */
    UIStringList sectionNames;
    UIString     fileName, anchor;
    CoreStr      line;
    size_t       at = 0, i;
    int          file = -1, section = 0;
    ListedCode  *last = NULL;

    core_array_init(&codes, sizeof(ListedCode));
    core_array_init(&sections, sizeof(ListedSection));
    sectionNames.add("");   /* z80asm's own, before any SECTION */
    memset(core_array_push(&sections), 0, sizeof(ListedSection));
    while (core_str_next_line((const char *)data, size, &at, &line)) {
        long    number;
        int     count;
        if (line.len > 1 && line.ptr[0] != ' ' && line.ptr[line.len - 1] == ':') {
            fileName.set(line.ptr, line.len - 1);   /* "util.asm:": its lines follow */
            file = s.addFile(line.ptr, line.len - 1);
            last = NULL;
            continue;
        }
        if (file < 0) {
            continue;
        }
        if (!decimalNumber(core_str_trim(core_str_make(line.ptr, line.len < 6 ? line.len : 6)),
                           &number)) {
            count = bytesOf(line);   /* bytes too many for the line before */
            if (last != NULL && count > 0 && core_str_trim(core_str_make(line.ptr,
                                                                   COLUMN_BYTES)).len == 0) {
                last->size += (uint32_t)count;
                CORE_ARRAY_AT(&sections, ListedSection, last->section)->pc += (uint32_t)count;
            }
            continue;
        }
        CoreStr text = line.len > COLUMN_TEXT ? core_str_make(line.ptr + COLUMN_TEXT,
                                                              line.len - COLUMN_TEXT)
                                              : core_str_make(line.ptr, 0);
        CoreStr named = sectionDirective(text);
        uint64_t offset;
        last = NULL;
        if (named.len > 0) {
            UIString name(named.ptr, named.len);
            section = sectionNames.find(name.cStr());
            if (section < 0) {
                section = sectionNames.add(name.cStr());
                memset(core_array_push(&sections), 0, sizeof(ListedSection));
            }
            continue;
        }
        ListedSection *in = CORE_ARRAY_AT(&sections, ListedSection, section);
        count = bytesOf(line);
        if (line.len > COLUMN_OFFSET + OFFSET_DIGITS && count > 0 &&
            hexNumber(core_str_make(line.ptr + COLUMN_OFFSET, OFFSET_DIGITS), &offset)) {
            ListedCode *c = (ListedCode *)core_array_push(&codes);
            c->file = file;
            c->line = (int)number;
            c->section = section;
            c->offset = (uint32_t)offset;
            c->size = (uint32_t)count;
            in->pc = (uint32_t)offset + (uint32_t)count;
            last = c;
            continue;
        }
        /* a line of no code: a label the map knows puts its section where it is */
        RdpAddress place;
        ideZ80asmLineName(fileName.cStr(), fileName.length(), (int)number, &anchor);
        if (!in->placed && s.sectionStart(anchor.cStr(), &place) && place.offset >= in->pc) {
            in->placed = true;
            in->base = place;
            in->base.offset -= in->pc;
        }
    }
    if (file < 0) {
        why->set("not a z80asm listing (no file's lines)");
        core_array_fini(&codes);
        core_array_fini(&sections);
        return false;
    }
    for (i = 0; i < codes.count; i++) {
        const ListedCode    *c = CORE_ARRAY_AT(&codes, ListedCode, i);
        const ListedSection *in = CORE_ARRAY_AT(&sections, ListedSection, c->section);
        RdpAddress           where;
        if (!in->placed) {
            continue;
        }
        where = in->base;
        where.offset += c->offset;
        s.addLine(c->file, c->line, where, where.offset + c->size);
    }
    core_array_fini(&codes);
    core_array_fini(&sections);
    return true;
}
