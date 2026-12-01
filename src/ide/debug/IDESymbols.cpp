#include "ide/debug/IDESymbols.h"

#include "ide/debug/IDECoff.h"
#include "ide/debug/IDEDwarf.h"
#include "ide/debug/IDENasm.h"
#include "ide/debug/IDESld.h"
#include "ide/debug/IDEZ88dk.h"

#include "core/alloc.h"
#include "core/arena.h"
#include "core/json.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Open Watcom's map -------------------------------------------------------------- */

static int hexValue(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = (char)(c | 0x20);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* `n` hex digits at `p`. */
static bool hexField(const char *p, size_t n, uint32_t *out)
{
    size_t i;
    *out = 0;
    for (i = 0; i < n; i++) {
        int v = hexValue(p[i]);
        if (v < 0) {
            return false;
        }
        *out = *out << 4 | (uint32_t)v;
    }
    return true;
}

/* Whether `line` holds `text`. */
static bool contains(CoreStr line, const char *text)
{
    size_t n = strlen(text), i;
    for (i = 0; i + n <= line.len; i++) {
        if (memcmp(line.ptr + i, text, n) == 0) {
            return true;
        }
    }
    return false;
}

/* One line of the map: the "Memory Map" box lists "SSSS:OOOO[*+] name"
 * lines (module headers between them) until the next box, whose title
 * line is indented and framed by '|'. */
static void watcomMapLine(IDESymbols &s, CoreStr line, bool *inSymbols)
{
    uint32_t segment, offset;
    size_t i, digits = 0;
    RdpAddress at;
    if (line.len > 0 && line.ptr[0] == ' ' && contains(line, "|")) {
        *inSymbols = contains(line, "Memory Map");
        return;
    }
    while (5 + digits < line.len && digits < 8 && hexValue(line.ptr[5 + digits]) >= 0) {
        digits++;   /* 4 digits for a real-mode offset, 8 for a 32-bit object's */
    }
    if (!*inSymbols || line.len < 11 || line.ptr[4] != ':' || !hexField(line.ptr, 4, &segment) ||
        (digits != 4 && digits != 8) || !hexField(line.ptr + 5, digits, &offset)) {
        return;
    }
    for (i = 5 + digits;
         i < line.len && (line.ptr[i] == ' ' || line.ptr[i] == '*' || line.ptr[i] == '+'); i++) {
    }
    if (i < line.len) {
        at.space = 0;
        at.segment = segment;
        at.offset = offset;
        s.add(line.ptr + i, line.len - i, at);
    }
}

static bool readWatcomMap(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    const char *text = (const char *)data;
    bool inSymbols = false;
    size_t i, start = 0;
    CORE_UNUSED(why);
    for (i = 0; i <= size; i++) {
        if (i == size || text[i] == '\n') {
            size_t end = i > start && text[i - 1] == '\r' ? i - 1 : i;
            watcomMapLine(s, core_str_make(text + start, end - start), &inSymbols);
            start = i + 1;
        }
    }
    return true;
}

typedef bool (*SymbolReader)(IDESymbols &s, const uint8_t *data, size_t size, UIString *why);

/* ---- z51-debug: z51c --debug's JSON ----------------------------------------- */

static const CoreJsonValue *member(const CoreJsonValue *o, const char *key)
{
    return o != NULL && o->type == CORE_JSON_OBJECT ? core_json_object_get(o, key) : NULL;
}

/* A number member, or -1. */
static int64_t numberOf(const CoreJsonValue *o, const char *key)
{
    const CoreJsonValue *v = member(o, key);
    return v != NULL && v->type == CORE_JSON_NUMBER ? v->as.number.integer : -1;
}

static size_t countOf(const CoreJsonValue *a)
{
    return a != NULL && a->type == CORE_JSON_ARRAY ? a->as.array.count : 0;
}

static const char *textOf(const CoreJsonValue *o, const char *key, size_t *length)
{
    const CoreJsonValue *v = member(o, key);
    if (v == NULL || v->type != CORE_JSON_STRING) {
        *length = 0;
        return "";
    }
    *length = v->as.string.len;
    return v->as.string.ptr;
}

static bool flagOf(const CoreJsonValue *o, const char *key)
{
    const CoreJsonValue *v = member(o, key);
    return v != NULL && v->type == CORE_JSON_BOOL && v->as.boolean;
}

/* z51's kinds of types, and what a byte's or a word's name says it is */
static const struct {
    const char *kind;
    IDETypeKind is;
} Z51_KINDS[] = {
    { "bool", IDE_TYPE_BOOL },    { "pointer", IDE_TYPE_POINTER }, { "array", IDE_TYPE_ARRAY },
    { "struct", IDE_TYPE_STRUCT }, { "enum", IDE_TYPE_ENUM },
};
static const struct {
    const char *name;
    IDETypeKind is;
    bool        isSigned;
} Z51_NUMBERS[] = {
    { "sbyte", IDE_TYPE_INTEGER, true }, { "sword", IDE_TYPE_INTEGER, true },
    { "fix", IDE_TYPE_FIXED, false },    { "sfix", IDE_TYPE_FIXED, true },
};

static void readZ51Type(IDEVariables &v, const CoreJsonValue *t, int base)
{
    IDEType type;
    size_t  n, kn;
    const char *name = textOf(t, "name", &n), *kind = textOf(t, "kind", &kn);
    memset(&type, 0, sizeof(type));
    type.kind = IDE_TYPE_INTEGER; /* byte, word: a bits', a function's address too */
    type.name = v.keep(name, n);
    type.size = (unsigned)numberOf(t, "size");
    type.element = base + (int)numberOf(t, "element");
    type.count = (unsigned)numberOf(t, "count");
    for (size_t i = 0; i < CORE_ARRAY_COUNT(Z51_KINDS); i++) {
        if (strlen(Z51_KINDS[i].kind) == kn && strncmp(Z51_KINDS[i].kind, kind, kn) == 0) {
            type.kind = Z51_KINDS[i].is;
        }
    }
    for (size_t i = 0; type.kind == IDE_TYPE_INTEGER && i < CORE_ARRAY_COUNT(Z51_NUMBERS); i++) {
        if (strlen(Z51_NUMBERS[i].name) == n && strncmp(Z51_NUMBERS[i].name, name, n) == 0) {
            type.kind = Z51_NUMBERS[i].is;
            type.isSigned = Z51_NUMBERS[i].isSigned;
        }
    }
    type.isSigned = type.isSigned || type.kind == IDE_TYPE_ENUM;
    v.addType(type);
    const CoreJsonValue *fields = member(t, "fields"), *values = member(t, "values");
    for (size_t i = 0; i < countOf(fields); i++) {
        const CoreJsonValue *f = fields->as.array.items[i];
        const char          *fn = textOf(f, "name", &n);
        v.addField(v.keep(fn, n), base + (int)numberOf(f, "type"),
                   (unsigned)numberOf(f, "offset"));
    }
    for (size_t i = 0; i < countOf(values); i++) {
        const CoreJsonValue *e = values->as.array.items[i];
        const CoreJsonValue *value = member(e, "value");
        const char          *en = textOf(e, "name", &n);
        v.addValue(v.keep(en, n), value != NULL && value->type == CORE_JSON_NUMBER
                                      ? value->as.number.integer
                                      : 0);
    }
}

static IDEVariable readZ51Variable(IDEVariables &v, const CoreJsonValue *o, int base)
{
    IDEVariable var;
    size_t      n, rn;
    const char *name = textOf(o, "name", &n), *reg = textOf(o, "register", &rn);
    const CoreJsonValue *live = member(o, "live");
    memset(&var, 0, sizeof(var));
    var.name = v.keep(name, n);
    var.type = base + (int)numberOf(o, "type");
    var.at.offset = (uint64_t)numberOf(o, "address");
    var.reg = rn > 0 ? v.keep(reg, rn) : NULL;
    var.where = var.reg != NULL ? IDE_IN_REGISTER : IDE_IN_MEMORY;
    if (countOf(live) == 2 && live->as.array.items[0]->type == CORE_JSON_NUMBER &&
        live->as.array.items[1]->type == CORE_JSON_NUMBER) {
        var.liveLow = (uint64_t)live->as.array.items[0]->as.number.integer;
        var.liveHigh = (uint64_t)live->as.array.items[1]->as.number.integer;
    }
    var.parameter = flagOf(o, "parameter");
    var.gone = flagOf(o, "gone");
    return var;
}

/* The types, the globals and each function's variables. */
static void readZ51Variables(IDEVariables &v, const CoreJsonValue *root)
{
    const CoreJsonValue *types = member(root, "types"), *globals = member(root, "globals");
    const CoreJsonValue *fns = member(root, "functions");
    int                  base = v.typeCount();
    size_t               i, k, n;
    for (i = 0; i < countOf(types); i++) {
        readZ51Type(v, types->as.array.items[i], base);
    }
    for (i = 0; i < countOf(globals); i++) {
        v.addGlobal(readZ51Variable(v, globals->as.array.items[i], base));
    }
    for (i = 0; i < countOf(fns); i++) {
        const CoreJsonValue *f = fns->as.array.items[i], *vars = member(f, "variables");
        const char          *name = textOf(f, "name", &n);
        RdpAddress           low;
        memset(&low, 0, sizeof(low));
        low.offset = (uint64_t)numberOf(f, "low");
        v.addScope(v.keep(name, n), low, (uint64_t)numberOf(f, "high"));
        for (k = 0; k < countOf(vars); k++) {
            v.addLocal(readZ51Variable(v, vars->as.array.items[k], base));
        }
    }
}

/* Every address is the program's own (the Spectrum's memory, space 0: the emulator's MODULE is
 * at 0); functions and globals as names, the line table as lines, the types and variables. */
static bool readZ51Debug(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    CoreArena            arena;
    CoreError            err;
    const CoreJsonValue *root, *files, *fns, *globals, *lines;
    int                 *fileIndex = NULL;
    size_t               i, nfiles;
    bool                 ok = true;
    core_arena_init(&arena, 0);
    root = core_json_parse(&arena, (const char *)data, size, NULL, &err);
    if (root == NULL || root->type != CORE_JSON_OBJECT) {
        why->set(root == NULL ? err.message : "not z51's debug information");
        core_arena_fini(&arena);
        return false;
    }
    files = member(root, "files");
    nfiles = countOf(files);
    fileIndex = (int *)core_alloc_zero(sizeof(int) * (nfiles ? nfiles : 1));
    for (i = 0; i < nfiles; i++) {
        const CoreJsonValue *f = files->as.array.items[i];
        fileIndex[i] = f->type == CORE_JSON_STRING ? s.addFile(f->as.string.ptr, f->as.string.len)
                                                   : -1;
    }
    fns = member(root, "functions");
    globals = member(root, "globals");
    for (int list = 0; list < 2; list++) {
        const CoreJsonValue *a = list == 0 ? fns : globals;
        for (i = 0; i < countOf(a); i++) {
            const CoreJsonValue *name = member(a->as.array.items[i], "name");
            int64_t              at = numberOf(a->as.array.items[i], list == 0 ? "low" : "address");
            if (name != NULL && name->type == CORE_JSON_STRING && at >= 0) {
                RdpAddress where;
                memset(&where, 0, sizeof(where));
                where.offset = (uint64_t)at;
                s.add(name->as.string.ptr, name->as.string.len, where);
            }
        }
    }
    lines = member(root, "lines");
    for (i = 0; i < countOf(lines); i++) {
        const CoreJsonValue *l = lines->as.array.items[i];
        int64_t file = numberOf(l, "file"), line = numberOf(l, "line");
        int64_t at = numberOf(l, "address"), length = numberOf(l, "length");
        if (file < 0 || (size_t)file >= nfiles || fileIndex[file] < 0 || line < 1 || at < 0 ||
            length < 0) {
            ok = false;
            continue;
        }
        RdpAddress where;
        memset(&where, 0, sizeof(where));
        where.offset = (uint64_t)at;
        s.addLine(fileIndex[file], (int)line, where, (uint64_t)(at + length));
    }
    readZ51Variables(s.variables(), root);
    if (!ok) {
        why->set("z51's line table has an entry out of place");
    }
    core_free(fileIndex);
    core_arena_fini(&arena);
    return ok;
}

static const struct {
    const char  *format;
    SymbolReader read;
} READERS[] = {
    { "coff-symbols", ideReadCoffSymbols },
    { "djgpp-dwarf", ideReadDjgppDwarf },
    { "nasm-listing", ideReadNasmListing },
    { "nasm-map", ideReadNasmMap },
    { "sjasmplus-sld", ideReadSld },
    { "watcom-dwarf", ideReadWatcomDwarf },
    { "watcom-map", readWatcomMap },
    { "z51-debug", readZ51Debug },
    { "z80asm-listing", ideReadZ80asmListing },
    { "z88dk-map", ideReadZ88dkMap },
};

/* ---- Table ----------------------------------------------------------------------- */

IDESymbols::IDESymbols()
{
    core_array_init(&_symbols, sizeof(IDESymbol *));
    core_array_init(&_lines, sizeof(IDESourceLine));
    core_array_init(&_sectionStarts, sizeof(RdpAddress));
}

IDESymbols::~IDESymbols()
{
    clear();
    core_array_fini(&_symbols);
    core_array_fini(&_lines);
    core_array_fini(&_sectionStarts);
}

void IDESymbols::addSection(const char *name, const RdpAddress &start)
{
    _sectionNames.add(name);
    core_array_append(&_sectionStarts, &start);
}

bool IDESymbols::sectionStart(const char *name, RdpAddress *out) const
{
    int i = _sectionNames.find(name);
    if (i < 0) {
        return false;
    }
    *out = *CORE_ARRAY_AT(&_sectionStarts, RdpAddress, (size_t)i);
    return true;
}

void IDESymbols::nameSources(const UIStringList &objects, const UIStringList &sources)
{
    for (int f = 0; f < _files.count(); f++) {
        CoreStr name = core_path_filename(core_str_from_cstr(_files.at(f).cStr()));
        for (int k = 0; k < objects.count() && k < sources.count(); k++) {
            CoreStr object = core_path_filename(core_str_from_cstr(objects.at(k).cStr()));
            if (name.len == object.len && core_str_eq_nocase(name, object)) {
                _files.set(f, sources.at(k).cStr());
                break;
            }
        }
    }
}

void IDESymbols::mapSources(const UIStringList &prefixes, const UIStringList &roots)
{
    for (int f = 0; f < _files.count(); f++) {
        for (int k = 0; k < prefixes.count() && k < roots.count(); k++) {
            const char *file = _files.at(f).cStr();
            size_t      n = prefixes.at(k).length();
            if (strncmp(file, prefixes.at(k).cStr(), n) == 0 && file[n] == '/') {
                CoreStrBuf path;
                core_strbuf_init(&path);
                core_strbuf_append_cstr(&path, roots.at(k).cStr());
                core_strbuf_append_cstr(&path, file + n);
                _files.set(f, core_strbuf_cstr(&path));
                core_strbuf_fini(&path);
                break;
            }
        }
    }
}

void IDESymbols::clear()
{
    size_t i;
    for (i = 0; i < _symbols.count; i++) {
        delete *CORE_ARRAY_AT(&_symbols, IDESymbol *, i);
    }
    core_array_clear(&_symbols);
    core_array_clear(&_lines);
    _files.clear();
    _sectionNames.clear();
    core_array_clear(&_sectionStarts);
    _mainSource.set("");
    _variables.clear();
}

const IDESymbol &IDESymbols::at(int index) const
{
    return **CORE_ARRAY_AT(&_symbols, IDESymbol *, (size_t)index);
}

const IDESourceLine &IDESymbols::lineEntry(int index) const
{
    return *CORE_ARRAY_AT(&_lines, IDESourceLine, (size_t)index);
}

void IDESymbols::add(const char *name, size_t length, const RdpAddress &at)
{
    IDESymbol *s = new IDESymbol;
    s->name.set(name, length);
    s->at = at;
    *(IDESymbol **)core_array_push(&_symbols) = s;
}

int IDESymbols::addFile(const char *name, size_t length)
{
    UIString file(name, length);
    int i;
    if (!_relativeTo.empty() && !core_path_is_absolute(core_str_make(name, length))) {
        CoreStrBuf path;
        core_strbuf_init(&path);
        core_strbuf_append_cstr(&path, _relativeTo.cStr());
        core_path_append(&path, core_str_make(name, length));
        core_path_normalize(&path);
        file.set(core_strbuf_cstr(&path), path.len);
        core_strbuf_fini(&path);
    }
    for (i = 0; i < _files.count(); i++) {
        if (strcmp(_files.at(i).cStr(), file.cStr()) == 0) {
            return i;
        }
    }
    return _files.add(file.cStr());
}

void IDESymbols::addLine(int file, int line, const RdpAddress &at, uint64_t end)
{
    IDESourceLine *l = (IDESourceLine *)core_array_push(&_lines);
    l->file = file;
    l->line = line;
    l->at = at;
    l->end = end;
}

static int compareAddresses(const RdpAddress &x, const RdpAddress &y)
{
    if (x.space != y.space) {
        return x.space < y.space ? -1 : 1;
    }
    if (x.segment != y.segment) {
        return x.segment < y.segment ? -1 : 1;
    }
    return x.offset < y.offset ? -1 : x.offset > y.offset;
}

static int byAddress(const void *a, const void *b)
{
    return compareAddresses((*(IDESymbol *const *)a)->at, (*(IDESymbol *const *)b)->at);
}

static int lineByAddress(const void *a, const void *b)
{
    return compareAddresses(((const IDESourceLine *)a)->at, ((const IDESourceLine *)b)->at);
}

void IDESymbols::sort()
{
    qsort(_symbols.data, _symbols.count, sizeof(IDESymbol *), byAddress);
    qsort(_lines.data, _lines.count, sizeof(IDESourceLine), lineByAddress);
}

bool IDESymbols::loadBytes(const void *data, size_t length, const char *format, UIString *why)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(READERS); i++) {
        if (strcmp(READERS[i].format, format) == 0) {
            UIString ignored;
            bool ok = READERS[i].read(*this, (const uint8_t *)data, length,
                                      why != NULL ? why : &ignored);
            sort();
            return ok;
        }
    }
    if (why != NULL) {
        why->set("unknown symbol format");
    }
    return false;
}

bool IDESymbols::load(const char *path, const char *format, UIString *why)
{
    char *data = NULL;
    size_t size = 0;
    CoreError err;
    bool ok;
    if (plat_file_read_all(path, &data, &size, &err) != CORE_STATUS_OK) {
        if (why != NULL) {
            why->set(err.message);
        }
        return false;
    }
    ok = loadBytes(data, size, format, why);
    core_free(data);
    return ok;
}

void IDESymbols::relocate(const RdpAddress &base)
{
    IDERelocation whole;
    memset(&whole, 0, sizeof(whole));
    whole.any = true;
    whole.base = base;
    relocate(&whole, 1);
}

void IDESymbols::relocate(const IDERelocation *rows, unsigned count)
{
    size_t  i;
    int64_t delta;
    for (i = 0; i < _symbols.count; i++) {
        ideRelocate(&(*CORE_ARRAY_AT(&_symbols, IDESymbol *, i))->at, rows, count, &delta);
    }
    for (i = 0; i < _lines.count; i++) {
        IDESourceLine *l = CORE_ARRAY_AT(&_lines, IDESourceLine, i);
        ideRelocate(&l->at, rows, count, &delta);
        l->end = (uint64_t)((int64_t)l->end + delta);
    }
    _variables.relocate(rows, count);
    sort();
}

int IDESymbols::fileOf(const char *path) const
{
    CoreStr name = core_path_filename(core_str_from_cstr(path));
    int     byName = -1;
    for (int i = 0; i < fileCount(); i++) {
        CoreStr other = core_path_filename(core_str_from_cstr(file(i).cStr()));
        if (strcmp(file(i).cStr(), path) == 0) {
            return i;
        }
        if (other.len == name.len && strncmp(other.ptr, name.ptr, name.len) == 0) {
            byName = i;
        }
    }
    return byName;
}

bool IDESymbols::resolve(const char *text, RdpAddress *out) const
{
    const char *plus = strrchr(text, '+');
    UIString    name(text, plus != NULL ? (size_t)(plus - text) : strlen(text));
    uint64_t    offset = 0;
    const IDESymbol *s = find(name.cStr());
    if (s == NULL) {
        return false;
    }
    if (plus != NULL) {
        char *end;
        offset = strtoull(plus + 1, &end, 16);
        if (end == plus + 1 || ((*end | 0x20) != 'h' && *end != '\0')) {
            return false;
        }
    }
    *out = s->at;
    out->offset += offset;
    return true;
}

const IDESymbol *IDESymbols::find(const char *name) const
{
    size_t i;
    for (i = 0; i < _symbols.count; i++) {
        const IDESymbol *s = *CORE_ARRAY_AT(&_symbols, IDESymbol *, i);
        if (strcmp(s->name.cStr(), name) == 0) {
            return s;
        }
    }
    return NULL;
}

const IDESymbol *IDESymbols::nearest(const RdpAddress &a, uint64_t *distance) const
{
    size_t lo = 0, hi = _symbols.count;
    const IDESymbol *best = NULL;
    while (lo < hi) {   /* the last one not after `a` */
        size_t mid = (lo + hi) / 2;
        const IDESymbol *s = *CORE_ARRAY_AT(&_symbols, IDESymbol *, mid);
        if (compareAddresses(s->at, a) <= 0) {
            best = s;
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (best == NULL || best->at.space != a.space || best->at.segment != a.segment) {
        return NULL;
    }
    *distance = a.offset - best->at.offset;
    return best;
}

void IDESymbols::describe(const RdpAddress &a, UIString *out, uint64_t within) const
{
    uint64_t distance = 0;
    const IDESymbol *s = nearest(a, &distance);
    char text[160];
    if (s == NULL || distance > within) {
        out->set("");
        return;
    }
    if (distance == 0) {
        snprintf(text, sizeof(text), "%s", s->name.cStr());
    } else {
        snprintf(text, sizeof(text), "%s+%Xh", s->name.cStr(), (unsigned)distance);
    }
    out->set(text);
}

const IDESourceLine *IDESymbols::lineAt(const RdpAddress &a) const
{
    size_t lo = 0, hi = _lines.count;
    const IDESourceLine *best = NULL;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const IDESourceLine *l = CORE_ARRAY_AT(&_lines, IDESourceLine, mid);
        if (compareAddresses(l->at, a) <= 0) {
            best = l;
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (best == NULL || best->at.space != a.space || best->at.segment != a.segment ||
        a.offset >= best->end) {
        return NULL;
    }
    return best;
}

unsigned IDESymbols::rangesOf(int file, int line, RdpRange *out, unsigned max) const
{
    size_t i;
    unsigned n = 0;
    for (i = 0; i < _lines.count && n < max; i++) {
        const IDESourceLine *l = CORE_ARRAY_AT(&_lines, IDESourceLine, i);
        if (l->file == file && l->line == line) {
            out[n].start = l->at;
            out[n].length = l->end - l->at.offset;
            n++;
        }
    }
    return n;
}

bool IDESymbols::addressOf(int file, int line, RdpAddress *out, int *actual) const
{
    const IDESourceLine *best = NULL;
    size_t i;
    for (i = 0; i < _lines.count; i++) {
        const IDESourceLine *l = CORE_ARRAY_AT(&_lines, IDESourceLine, i);
        if (l->file == file && l->line >= line &&
            (best == NULL || l->line < best->line ||
             (l->line == best->line && compareAddresses(l->at, best->at) < 0))) {
            best = l;
        }
    }
    if (best == NULL) {
        return false;
    }
    *out = best->at;
    *actual = best->line;
    return true;
}
