#include "ide/debug/IDEVariables.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_DEPTH = 4, MAX_ELEMENTS = 16 };

bool ideRelocate(RdpAddress *a, const IDERelocation *rows, unsigned count, int64_t *delta)
{
    for (unsigned i = 0; i < count && a->space == 0; i++) {
        const IDERelocation &r = rows[i];
        if (r.any) {
            a->space = r.base.space;
            a->segment += r.base.segment;
            a->offset += r.base.offset;
            *delta = (int64_t)r.base.offset;
            return true;
        }
        if (a->segment == r.segment && a->offset >= r.low && a->offset < r.high) {
            a->space = r.base.space;
            a->segment = r.base.segment;
            a->offset = (uint64_t)((int64_t)a->offset + r.delta);
            *delta = r.delta;
            return true;
        }
    }
    *delta = 0;
    return false;
}

IDEVariables::IDEVariables() : _membersOf(-1), _lastScope(-1), _language(IDE_LANGUAGE_Z51),
                               _big(false)
{
    core_arena_init(&_texts, 0);
    core_array_init(&_types, sizeof(IDEType));
    core_array_init(&_fields, sizeof(IDEField));
    core_array_init(&_values, sizeof(IDEEnumValue));
    core_array_init(&_globals, sizeof(IDEVariable));
    core_array_init(&_scopes, sizeof(IDEScope));
    core_array_init(&_locals, sizeof(IDEVariable));
    core_array_init(&_unwinds, sizeof(IDEUnwind));
}

IDEVariables::~IDEVariables()
{
    core_arena_fini(&_texts);
    core_array_fini(&_types);
    core_array_fini(&_fields);
    core_array_fini(&_values);
    core_array_fini(&_globals);
    core_array_fini(&_scopes);
    core_array_fini(&_locals);
    core_array_fini(&_unwinds);
}

void IDEVariables::clear()
{
    core_arena_reset(&_texts);
    core_array_clear(&_types);
    core_array_clear(&_fields);
    core_array_clear(&_values);
    core_array_clear(&_globals);
    core_array_clear(&_scopes);
    core_array_clear(&_locals);
    core_array_clear(&_unwinds);
    _membersOf = -1;
    _lastScope = -1;
    _language = IDE_LANGUAGE_Z51;
    _big = false;
}

/* ---- Reading ------------------------------------------------------------------------ */

const char *IDEVariables::keep(const char *text, size_t length)
{
    return core_arena_strndup(&_texts, text, length);
}

int IDEVariables::addType(const IDEType &type)
{
    IDEType t = type;
    t.first = 0;
    t.members = 0;
    core_array_append(&_types, &t);
    _membersOf = (int)_types.count - 1;
    return _membersOf;
}

IDEType &IDEVariables::editType(int i)
{
    return *CORE_ARRAY_AT(&_types, IDEType, (size_t)i);
}

/* The type members go to: their first is set by the first one. */
static IDEType *membersType(CoreArray *types, int index, size_t count)
{
    IDEType *t = CORE_ARRAY_AT(types, IDEType, (size_t)index);
    if (t->members == 0) {
        t->first = (int)count;
    }
    t->members++;
    return t;
}

void IDEVariables::addField(const char *name, int type, unsigned offset, unsigned bitSize,
                            unsigned bitOffset)
{
    IDEField f = { name, type, offset, (uint8_t)bitSize, (uint8_t)bitOffset };
    membersType(&_types, _membersOf, _fields.count);
    core_array_append(&_fields, &f);
}

void IDEVariables::addValue(const char *name, int64_t value)
{
    IDEEnumValue v = { name, value };
    membersType(&_types, _membersOf, _values.count);
    core_array_append(&_values, &v);
}

void IDEVariables::alias(int type, int of)
{
    IDEType *t = &editType(type);
    const char *name = t->name;
    *t = this->type(of);
    t->name = name;
}

void IDEVariables::addGlobal(const IDEVariable &v)
{
    core_array_append(&_globals, &v);
}

int IDEVariables::addScope(const char *name, const RdpAddress &low, uint64_t high, int parent)
{
    IDEScope s;
    memset(&s, 0, sizeof(s));
    s.name = name;
    s.low = low;
    s.high = high;
    s.first = (int)_locals.count;
    s.parent = parent;
    s.slot = 2;
    core_array_append(&_scopes, &s);
    _lastScope = (int)_scopes.count - 1;
    return _lastScope;
}

IDEScope &IDEVariables::editScope(int i)
{
    return *CORE_ARRAY_AT(&_scopes, IDEScope, (size_t)i);
}

void IDEVariables::addLocal(const IDEVariable &v)
{
    CORE_ARRAY_AT(&_scopes, IDEScope, (size_t)_lastScope)->count++;
    core_array_append(&_locals, &v);
}

void IDEVariables::addUnwind(int scope, const IDEUnwind &row)
{
    IDEScope &s = editScope(scope);
    if (s.unwinds == 0) {
        s.firstUnwind = (int)_unwinds.count;
    }
    CORE_ASSERT(s.firstUnwind + s.unwinds == (int)_unwinds.count);
    s.unwinds++;
    core_array_append(&_unwinds, &row);
}

void IDEVariables::relocate(const IDERelocation *rows, unsigned count)
{
    size_t  i;
    int64_t delta;
    for (i = 0; i < _globals.count; i++) {
        ideRelocate(&CORE_ARRAY_AT(&_globals, IDEVariable, i)->at, rows, count, &delta);
    }
    for (i = 0; i < _scopes.count; i++) {
        IDEScope *s = CORE_ARRAY_AT(&_scopes, IDEScope, i);
        ideRelocate(&s->low, rows, count, &delta);
        s->high = (uint64_t)((int64_t)s->high + delta);
        for (int k = 0; k < s->count; k++) {   /* its locals: statics, registers' ranges */
            IDEVariable *v = CORE_ARRAY_AT(&_locals, IDEVariable, (size_t)(s->first + k));
            int64_t      moved;
            if (v->where == IDE_IN_MEMORY) {
                ideRelocate(&v->at, rows, count, &moved);
            }
            if (v->liveLow || v->liveHigh) {
                v->liveLow = (uint64_t)((int64_t)v->liveLow + delta);
                v->liveHigh = (uint64_t)((int64_t)v->liveHigh + delta);
            }
        }
    }
}

/* ---- What there is ------------------------------------------------------------------ */

const IDEType &IDEVariables::type(int i) const
{
    return *CORE_ARRAY_AT(&_types, IDEType, (size_t)i);
}

const IDEField &IDEVariables::field(int i) const
{
    return *CORE_ARRAY_AT(&_fields, IDEField, (size_t)i);
}

const IDEEnumValue &IDEVariables::value(int i) const
{
    return *CORE_ARRAY_AT(&_values, IDEEnumValue, (size_t)i);
}

const IDEVariable &IDEVariables::global(int i) const
{
    return *CORE_ARRAY_AT(&_globals, IDEVariable, (size_t)i);
}

const IDEScope &IDEVariables::scope(int i) const
{
    return *CORE_ARRAY_AT(&_scopes, IDEScope, (size_t)i);
}

const IDEVariable &IDEVariables::local(int i) const
{
    return *CORE_ARRAY_AT(&_locals, IDEVariable, (size_t)i);
}

const IDEUnwind &IDEVariables::unwind(int i) const
{
    return *CORE_ARRAY_AT(&_unwinds, IDEUnwind, (size_t)i);
}

static bool holds(const IDEScope &s, const RdpAddress &at)
{
    return s.low.space == at.space && s.low.segment == at.segment && at.offset >= s.low.offset &&
           at.offset < s.high;
}

int IDEVariables::scopeAt(const RdpAddress &at) const
{
    int best = -1;
    for (int i = 0; i < scopeCount(); i++) {
        const IDEScope &s = scope(i);
        /* the innermost: the smallest that holds it */
        if (holds(s, at) &&
            (best < 0 || s.high - s.low.offset < scope(best).high - scope(best).low.offset)) {
            best = i;
        }
    }
    return best;
}

int IDEVariables::functionOf(int s) const
{
    for (int depth = 0; s >= 0 && scope(s).parent >= 0 && depth < scopeCount(); depth++) {
        s = scope(s).parent;
    }
    return s;
}

int IDEVariables::functionNamed(const char *name) const
{
    for (int i = 0; i < scopeCount(); i++) {
        if (scope(i).parent < 0 && strcmp(scope(i).name, name) == 0) {
            return i;
        }
    }
    return -1;
}

const IDEUnwind *IDEVariables::unwindAt(int function, const RdpAddress &at) const
{
    const IDEScope &f = scope(function);
    uint64_t        offset = at.offset - f.low.offset;
    if (!holds(f, at)) {
        return NULL;
    }
    for (int i = 0; i < f.unwinds; i++) {
        const IDEUnwind &u = unwind(f.firstUnwind + i);
        if (offset >= u.low && offset < u.high) {
            return &u;
        }
    }
    return NULL;
}

bool IDEVariables::inRegister(const IDEVariable &v, const RdpAddress &at)
{
    return v.liveLow == 0 && v.liveHigh == 0 ? true
                                             : at.offset >= v.liveLow && at.offset < v.liveHigh;
}

uint64_t ideBytesNumber(const uint8_t *bytes, unsigned n, bool big)
{
    uint64_t v = 0;
    n = n > 8 ? 8 : n;
    for (unsigned i = 0; i < n; i++) {
        v = v << 8 | bytes[big ? i : n - 1 - i];
    }
    return v;
}

void ideNumberBytes(uint64_t v, unsigned n, bool big, uint8_t *bytes)
{
    for (unsigned i = 0; i < n; i++) {
        bytes[big ? n - 1 - i : i] = i < 8 ? (uint8_t)(v >> (8 * i)) : 0;
    }
}

void ideLittleBytes(const uint8_t *bytes, unsigned n, bool big, uint8_t *out)
{
    for (unsigned i = 0; i < n; i++) {
        out[i] = bytes[big ? n - 1 - i : i];
    }
}

bool IDEVariables::fieldBytes(const IDEField &f, const uint8_t *bytes, size_t size,
                              uint8_t *out) const
{
    unsigned n = type(f.type).size;
    if (f.offset + n > size) {
        return false;
    }
    if (f.bitSize == 0 || n > 8) {
        memcpy(out, bytes + f.offset, n);
        return true;
    }
    uint64_t v = ideBytesNumber(bytes + f.offset, n, _big) >> f.bitOffset;
    v &= f.bitSize >= 64 ? ~(uint64_t)0 : (((uint64_t)1 << f.bitSize) - 1);
    if (type(f.type).isSigned && f.bitSize < 64 && (v >> (f.bitSize - 1) & 1)) {
        v |= ~(uint64_t)0 << f.bitSize;   /* a signed bit field's sign */
    }
    ideNumberBytes(v, n, _big, out);
    return true;
}

/* ---- Values as text ------------------------------------------------------------------ */

static int64_t signExtend(uint64_t v, unsigned size)
{
    unsigned bits = size * 8;
    return bits >= 64 || !(v >> (bits - 1) & 1) ? (int64_t)v : (int64_t)(v - ((uint64_t)1 << bits));
}

void ideAppendNumber(uint64_t magnitude, bool negative, CoreStrBuf *out)
{
    char digits[24];
    int  k = 0;
    do {
        digits[k++] = (char)('0' + (int)(magnitude % 10));
        magnitude /= 10;
    } while (magnitude != 0);
    if (negative) {
        core_strbuf_append_char(out, '-');
    }
    while (k > 0) {
        core_strbuf_append_char(out, digits[--k]);
    }
}

static void appendInteger(int64_t n, CoreStrBuf *out)
{
    ideAppendNumber(n < 0 ? (uint64_t)0 - (uint64_t)n : (uint64_t)n, n < 0, out);
}

void ideEncodeExtended(double v, uint8_t *b)
{
    int      exponent = 0;
    unsigned sign = v < 0 ? 0x8000u : 0;
    uint64_t mantissa = 0;
    v = fabs(v);
    if (v != v) {
        exponent = 0x7FFF, mantissa = (uint64_t)0xC000u << 48;
    } else if (v == HUGE_VAL) {
        exponent = 0x7FFF, mantissa = (uint64_t)0x8000u << 48;
    } else if (v != 0) {
        double m = frexp(v, &exponent);   /* v = m * 2^exponent, m in [0.5, 1) */
        mantissa = (uint64_t)ldexp(m, 64);
        exponent += 16382;
    }
    for (unsigned i = 0; i < 8; i++) {
        b[i] = (uint8_t)(mantissa >> (8 * i));
    }
    b[8] = (uint8_t)exponent;
    b[9] = (uint8_t)((exponent >> 8) | (sign >> 8));
}

bool ideFloatKind(unsigned size, CoreFloatKind *out)
{
    static const CoreFloatKind KINDS[] = { CORE_FLOAT32, CORE_FLOAT64, CORE_FLOAT80,
                                           CORE_FLOAT48 };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(KINDS); i++) {
        if (core_float_size(KINDS[i]) == size) {
            *out = KINDS[i];
            return true;
        }
    }
    return false;
}

void ideFormatFloat(const uint8_t *bytes, unsigned size, CoreStrBuf *out)
{
    CoreFloatKind kind;
    char          text[64];
    if (!ideFloatKind(size, &kind)) {
        core_strbuf_append_cstr(out, "?");
        return;
    }
    core_float_format(kind, bytes, text, sizeof(text));   /* exact, every digit it needs */
    core_strbuf_append_cstr(out, text);
}

/* A character as C writes it inside quotes. */
static void appendChar(unsigned c, char quote, CoreStrBuf *out)
{
    static const struct {
        unsigned    c;
        const char *text;
    } ESCAPES[] = {
        { '\n', "\\n" }, { '\r', "\\r" }, { '\t', "\\t" }, { '\0', "\\0" }, { '\\', "\\\\" },
    };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ESCAPES); i++) {
        if (ESCAPES[i].c == c) {
            core_strbuf_append_cstr(out, ESCAPES[i].text);
            return;
        }
    }
    if (c == (unsigned)quote) {
        core_strbuf_append_fmt(out, "\\%c", quote);
    } else if (c >= 0x20 && c < 0x7F) {
        core_strbuf_append_char(out, (char)c);
    } else {
        core_strbuf_append_fmt(out, "\\x%02X", c);
    }
}

/* `count` characters as a C string: up to the first NUL. */
static void appendString(unsigned count, const uint8_t *bytes, CoreStrBuf *out)
{
    core_strbuf_append_char(out, '"');
    for (unsigned i = 0; i < count && bytes[i] != 0; i++) {
        appendChar(bytes[i], '"', out);
    }
    core_strbuf_append_char(out, '"');
}

void ideFormatString(unsigned count, const uint8_t *bytes, UIString *out)
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    appendString(count, bytes, &text);
    out->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
}

/* The kinds whose bits a format other than the default shows as a number. */
static bool numeric(IDETypeKind kind)
{
    static const IDETypeKind KINDS[] = { IDE_TYPE_INTEGER, IDE_TYPE_CHAR, IDE_TYPE_ENUM,
                                         IDE_TYPE_POINTER, IDE_TYPE_FIXED };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(KINDS); i++) {
        if (KINDS[i] == kind) {
            return true;
        }
    }
    return false;
}

static void appendHex(uint64_t raw, unsigned digits, CoreStrBuf *out)
{
    for (unsigned i = digits; i > 0; i--) {
        core_strbuf_append_char(out, "0123456789ABCDEF"[(raw >> (4 * (i - 1))) & 15]);
    }
}

/* A nibble a decimal digit, the leading zeros left out; false when one is no digit. */
static bool appendBcd(uint64_t raw, unsigned digits, CoreStrBuf *out)
{
    bool started = false;
    for (unsigned i = digits; i > 0; i--) {
        if (((raw >> (4 * (i - 1))) & 15) > 9) {
            return false;
        }
    }
    for (unsigned i = digits; i > 0; i--) {
        unsigned d = (unsigned)(raw >> (4 * (i - 1))) & 15;
        if (d != 0 || started || i == 1) {
            core_strbuf_append_char(out, (char)('0' + d));
            started = true;
        }
    }
    return true;
}

void ideFormatBits(uint64_t raw, unsigned bits, bool isSigned, IDEValueFormat format,
                   CoreStrBuf *out)
{
    unsigned bytes = (bits + 7) / 8, digits = (bits + 3) / 4;
    raw &= bits >= 64 ? ~(uint64_t)0 : (((uint64_t)1 << bits) - 1);
    if (format == IDE_FORMAT_DEFAULT) {
        format = isSigned ? IDE_FORMAT_SIGNED : IDE_FORMAT_UNSIGNED;
    }
    switch (format) {
    case IDE_FORMAT_SIGNED:
        appendInteger(signExtend(raw, bytes), out);
        break;
    case IDE_FORMAT_HEX:   /* a 0 before a letter, as the disassembler: read back as a number */
        if (((raw >> (4 * (digits - 1))) & 15) > 9) {
            core_strbuf_append_char(out, '0');
        }
        appendHex(raw, digits, out);
        core_strbuf_append_char(out, 'h');
        break;
    case IDE_FORMAT_BINARY:
        for (unsigned i = bits; i > 0; i--) {
            core_strbuf_append_char(out, (char)('0' + (int)((raw >> (i - 1)) & 1)));
        }
        core_strbuf_append_char(out, 'b');
        break;
    case IDE_FORMAT_CHAR:
        core_strbuf_append_char(out, '\'');
        for (unsigned i = 0; i < bytes; i++) {
            appendChar((unsigned)(raw >> (8 * i)) & 0xFF, '\'', out);
        }
        core_strbuf_append_char(out, '\'');
        break;
    case IDE_FORMAT_BCD:
        if (!appendBcd(raw, digits, out)) {
            appendHex(raw, digits, out);
            core_strbuf_append_cstr(out, "h (not BCD)");
        }
        break;
    default:
        ideAppendNumber(raw, false, out);
        break;
    }
}

enum { EDIT_CHARS = 200 };   /* what Set value's input holds */

void ideEditBits(uint64_t raw, unsigned bits, bool isSigned, IDEValueFormat format,
                 CoreStrBuf *out)
{
    ideFormatBits(raw, bits, isSigned, format == IDE_FORMAT_BCD ? IDE_FORMAT_HEX : format, out);
}

void IDEVariables::editText(int index, const uint8_t *bytes, size_t size, IDEValueFormat as,
                            UIString *out) const
{
    const IDEType &t = type(index);
    bool           number = t.kind == IDE_TYPE_INTEGER || t.kind == IDE_TYPE_CHAR ||
                  (t.kind == IDE_TYPE_POINTER && !t.far) ||
                  (numeric(t.kind) && as != IDE_FORMAT_DEFAULT);
    if (!number || size < t.size || t.size == 0 || t.size > 8) {
        format(index, bytes, size, EDIT_CHARS, out, as);
        return;
    }
    uint64_t   raw = ideBytesNumber(bytes, t.size, _big);
    CoreStrBuf b;
    if (as == IDE_FORMAT_DEFAULT && t.kind == IDE_TYPE_POINTER) {
        as = IDE_FORMAT_HEX;
    }
    core_strbuf_init(&b);
    ideEditBits(raw, t.size * 8, t.isSigned, as, &b);
    out->set(core_strbuf_cstr(&b), b.len);
    core_strbuf_fini(&b);
}

bool IDEVariables::takesFormat(int index) const
{
    const IDEType &t = type(index);
    if (t.kind == IDE_TYPE_ARRAY) {
        return takesFormat(t.element);
    }
    for (int i = 0; t.kind == IDE_TYPE_STRUCT && i < t.members; i++) {
        if (takesFormat(field(t.first + i).type)) {
            return true;
        }
    }
    return numeric(t.kind);
}

void IDEVariables::formatInto(int index, const uint8_t *bytes, size_t size, int depth,
                              IDEValueFormat as, CoreStrBuf *out) const
{
    const IDEType &t = type(index);
    if (size < t.size || depth > MAX_DEPTH) {
        core_strbuf_append_cstr(out, depth > MAX_DEPTH ? "{...}" : "?");
        return;
    }
    uint64_t raw = t.size <= 8 ? ideBytesNumber(bytes, t.size, _big) : 0;
    int64_t  number = t.isSigned ? signExtend(raw, t.size) : (int64_t)raw;
    if (as != IDE_FORMAT_DEFAULT && numeric(t.kind) && t.size > 0 && t.size <= 8) {
        ideFormatBits(raw, t.size * 8, t.isSigned, as, out);
        return;
    }
    switch (t.kind) {
    case IDE_TYPE_INTEGER:
        appendInteger(number, out);
        break;
    case IDE_TYPE_CHAR:
        appendInteger(number, out);
        core_strbuf_append_cstr(out, " '");
        appendChar((unsigned)(raw & 0xFF), '\'', out);
        core_strbuf_append_char(out, '\'');
        break;
    case IDE_TYPE_FLOAT: {
        uint8_t little[16];
        ideLittleBytes(bytes, t.size < sizeof little ? t.size : sizeof little, _big, little);
        ideFormatFloat(little, t.size, out);
        break;
    }
    case IDE_TYPE_VOID:
        core_strbuf_append_cstr(out, "void");
        break;
    case IDE_TYPE_FIXED: { /* thousandths, rounded; the trailing zeros left out */
        int64_t milli = (number * 1000 + (number < 0 ? -128 : 128)) / 256;
        char    text[32];
        snprintf(text, sizeof(text), "%s%ld.%03ld", milli < 0 ? "-" : "",
                 (long)((milli < 0 ? -milli : milli) / 1000),
                 (long)((milli < 0 ? -milli : milli) % 1000));
        size_t n = strlen(text);
        while (text[n - 1] == '0' && text[n - 2] != '.') {
            text[--n] = 0;
        }
        core_strbuf_append_cstr(out, text);
        break;
    }
    case IDE_TYPE_BOOL:
        core_strbuf_append_cstr(out, raw ? "true" : "false");
        break;
    case IDE_TYPE_ENUM: {
        for (int i = 0; i < t.members; i++) {
            if (value(t.first + i).value == number) {
                core_strbuf_append_cstr(out, value(t.first + i).name);
                return;
            }
        }
        appendInteger(number, out);
        break;
    }
    case IDE_TYPE_POINTER:
        if (raw == 0) {
            core_strbuf_append_cstr(out, _language == IDE_LANGUAGE_C ? "NULL" : "null");
        } else if (t.far) {
            core_strbuf_append_fmt(out, "%04X:%04Xh", (unsigned)(raw >> 16),
                                   (unsigned)(raw & 0xFFFF));
        } else {
            core_strbuf_append_fmt(out, "%0*lXh", (int)t.size * 2, (unsigned long)raw);
        }
        break;
    case IDE_TYPE_ARRAY: {
        const IDEType &e = type(t.element);
        if (e.kind == IDE_TYPE_CHAR && e.size == 1 && as == IDE_FORMAT_DEFAULT) {
            appendString(t.count, bytes, out);
            break;
        }
        core_strbuf_append_char(out, '[');
        for (unsigned i = 0; i < t.count && i < MAX_ELEMENTS; i++) {
            core_strbuf_append_cstr(out, i ? ", " : "");
            formatInto(t.element, bytes + i * e.size, size - i * e.size, depth + 1, as, out);
        }
        core_strbuf_append_cstr(out, t.count > MAX_ELEMENTS ? ", ...]" : "]");
        break;
    }
    case IDE_TYPE_STRUCT:
        core_strbuf_append_char(out, '{');
        for (int i = 0; i < t.members; i++) {
            const IDEField &f = field(t.first + i);
            uint8_t         part[16];
            core_strbuf_append_fmt(out, "%s%s: ", i ? ", " : "", f.name);
            if (f.bitSize > 0 && type(f.type).size <= sizeof(part) &&
                fieldBytes(f, bytes, size, part)) {
                formatInto(f.type, part, type(f.type).size, depth + 1, as, out);
            } else {
                formatInto(f.type, bytes + f.offset, size - f.offset, depth + 1, as, out);
            }
        }
        core_strbuf_append_char(out, '}');
        break;
    }
}

void IDEVariables::format(int index, const uint8_t *bytes, size_t size, size_t chars,
                          UIString *out, IDEValueFormat as) const
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    formatInto(index, bytes, size, 0, as, &text);
    if (text.len > chars && chars > 3) {
        core_strbuf_truncate(&text, chars - 3);
        core_strbuf_append_cstr(&text, "...");
    }
    out->set(text.data ? text.data : "", text.len);
    core_strbuf_fini(&text);
}

void IDEVariables::typeName(int index, UIString *out) const
{
    const IDEType &t = type(index);
    CoreStrBuf     text;
    UIString       element;
    bool composed = (t.kind == IDE_TYPE_POINTER || t.kind == IDE_TYPE_ARRAY) &&
                    (_language == IDE_LANGUAGE_Z51 || t.name[0] == '\0');
    core_strbuf_init(&text);
    if (!composed) {
        core_strbuf_append_cstr(&text, t.name);
    } else if (t.kind == IDE_TYPE_POINTER) {
        typeName(t.element, &element);
        if (_language == IDE_LANGUAGE_C) {   /* char *, char **, char far * */
            size_t n = element.length();
            bool   stars = n > 0 && element.cStr()[n - 1] == '*' && !t.far;
            core_strbuf_append_fmt(&text, stars ? "%s%s*" : "%s %s*", element.cStr(),
                                   t.far ? "far " : "");
        } else {
            core_strbuf_append_fmt(&text, "*%s", element.cStr());
        }
    } else { /* the element's name, then the dimensions from the outer: int[2][3] */
        int inner = index;
        while (type(inner).kind == IDE_TYPE_ARRAY && type(inner).name[0] == '\0' &&
               type(inner).element >= 0 && inner != type(inner).element) {
            inner = type(inner).element;
        }
        typeName(inner, &element);
        core_strbuf_append_cstr(&text, element.cStr());
        for (int a = index; a != inner; a = type(a).element) {
            core_strbuf_append_fmt(&text, "[%u]", type(a).count);
        }
    }
    out->set(text.data ? text.data : "", text.len);
    core_strbuf_fini(&text);
}
