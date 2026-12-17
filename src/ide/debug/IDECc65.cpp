/*
 * ide/debug/IDECc65.cpp - ld65's debug file (see IDECc65.h).
 */
#include "ide/debug/IDECc65.h"

#include "ide/debug/IDENesFile.h"

#include "core/array.h"
#include "core/str.h"

#include <stdlib.h>
#include <string.h>

enum { LINE_ASSEMBLER = 0, LINE_C = 1, LINE_MACRO = 2 };

namespace {

/* Where a segment runs (the CPU's address), its size and, when it is in the output file,
 * where. */
struct Seg {
    uint32_t start, size, ooffs;
    bool     output;
};

struct Span {
    uint32_t seg, start, size;
};

struct File {
    CoreStr name, mods;
    int     index;   /* IDESymbols', -1 until a line needs it */
};

struct Module {
    bool lib, c;
};

struct Line {
    uint32_t file, line, type;
    CoreStr  spans;
};

struct Sym {
    CoreStr  name;
    uint32_t value, parent, seg;
    bool     label;
};

const uint32_t NONE = UINT32_MAX;

/* The value of `key` in a record's pairs ("a=1,b=\"x,y\""), without its quotes; false if
 * the record has none. */
bool valueOf(CoreStr pairs, const char *key, CoreStr *out)
{
    size_t n = strlen(key), i = 0;
    while (i < pairs.len) {
        size_t start = i, end;
        bool   quoted = false;
        while (i < pairs.len && (quoted || pairs.ptr[i] != ',')) {
            quoted = pairs.ptr[i] == '"' ? !quoted : quoted;
            i++;
        }
        end = i++;
        if (end - start > n && memcmp(pairs.ptr + start, key, n) == 0 &&
            pairs.ptr[start + n] == '=') {
            CoreStr v = core_str_make(pairs.ptr + start + n + 1, end - start - n - 1);
            if (v.len >= 2 && v.ptr[0] == '"' && v.ptr[v.len - 1] == '"') {
                v = core_str_make(v.ptr + 1, v.len - 2);
            }
            *out = v;
            return true;
        }
    }
    return false;
}

/* A number ("12", "0x0080C9") at the start of `text`, *text moved past it. */
bool number(CoreStr *text, uint32_t *out)
{
    char        buf[16];
    char       *end;
    size_t      n = 0;
    while (n < text->len && n < sizeof buf - 1 && text->ptr[n] != '+') {
        buf[n] = text->ptr[n];
        n++;
    }
    buf[n] = '\0';
    if (n == 0) {
        return false;
    }
    unsigned long v = strtoul(buf, &end, 0);
    if (*end != '\0') {
        return false;
    }
    *out = (uint32_t)v;
    *text = core_str_make(text->ptr + n, text->len - n);
    return true;
}

bool numberOf(CoreStr pairs, const char *key, uint32_t *out)
{
    CoreStr v;
    return valueOf(pairs, key, &v) && number(&v, out);
}

/* The next id of a list ("3+12+34"), *list moved past it. */
bool nextId(CoreStr *list, uint32_t *out)
{
    if (list->len > 0 && list->ptr[0] == '+') {
        *list = core_str_make(list->ptr + 1, list->len - 1);
    }
    return number(list, out);
}

/* The element `id` of `a` (grown with zeros up to it: a record's own id, at most one per
 * byte of the file). */
void *slot(CoreArray *a, uint32_t id)
{
    while (a->count <= id) {
        memset(core_array_push(a), 0, a->elem_size);
    }
    return (char *)a->data + (size_t)id * a->elem_size;
}

/* The element `id` of `a`, or NULL if none has that id (an id a record names). */
template <class T> T *find(CoreArray *a, uint32_t id)
{
    return id < a->count ? (T *)a->data + id : NULL;
}

struct Reader {
    IDESymbols &s;
    CoreArray   segs, spans, files, mods, lines, syms;   /* by id; lines in order */
    int         prg;                                     /* the PRG ROM's space, or -1 */
    uint32_t    prgStart;                                /* where it starts in the file */

    explicit Reader(IDESymbols &symbols)
        : s(symbols), prg(symbols.bankSpace("prg", IDE_NES_PRG_BITS).space),
          prgStart(IDE_INES_HEADER)
    {
        core_array_init(&segs, sizeof(Seg));
        core_array_init(&spans, sizeof(Span));
        core_array_init(&files, sizeof(File));
        core_array_init(&mods, sizeof(Module));
        core_array_init(&lines, sizeof(Line));
        core_array_init(&syms, sizeof(Sym));
    }

    ~Reader()
    {
        core_array_fini(&segs);
        core_array_fini(&spans);
        core_array_fini(&files);
        core_array_fini(&mods);
        core_array_fini(&lines);
        core_array_fini(&syms);
    }

    void seg(CoreStr pairs, uint32_t id)
    {
        Seg *x = (Seg *)slot(&segs, id);
        numberOf(pairs, "start", &x->start);
        numberOf(pairs, "size", &x->size);
        x->output = numberOf(pairs, "ooffs", &x->ooffs);
    }

    /* A trainer: a segment of the file right after the header that the CPU sees at 7000h, up
     * to 512 bytes (the rest of the trainer padding); the PRG ROM after it. */
    void findTrainer()
    {
        for (size_t i = 0; i < segs.count; i++) {
            const Seg *x = CORE_ARRAY_AT(&segs, Seg, i);
            if (x->output && x->ooffs == IDE_INES_HEADER && x->start == IDE_INES_TRAINER_AT &&
                x->size > 0 && x->size <= IDE_INES_TRAINER) {
                prgStart = IDE_INES_HEADER + IDE_INES_TRAINER;
            }
        }
    }

    /* What the CPU runs at `address` of segment `id`: the PRG ROM's byte (D-110) when the
     * target has its space and the segment runs from the ROM it is in (the .nes file's, past
     * its header and trainer), else the CPU's address. */
    RdpAddress place(uint32_t id, uint32_t address)
    {
        const Seg *x = find<Seg>(&segs, id);
        RdpAddress at;
        memset(&at, 0, sizeof(at));
        at.offset = address;
        if (prg >= 0 && x != NULL && x->output && x->start >= IDE_NES_PRG_FROM &&
            x->ooffs >= prgStart && address >= x->start) {
            at.space = (uint8_t)prg;
            at.offset = x->ooffs - prgStart + (address - x->start);
        }
        return at;
    }

    void span(CoreStr pairs, uint32_t id)
    {
        Span *x = (Span *)slot(&spans, id);
        numberOf(pairs, "seg", &x->seg);
        numberOf(pairs, "start", &x->start);
        numberOf(pairs, "size", &x->size);
    }

    void file(CoreStr pairs, uint32_t id)
    {
        File *x = (File *)slot(&files, id);
        valueOf(pairs, "name", &x->name);
        valueOf(pairs, "mod", &x->mods);
        x->index = -1;
    }

    void mod(CoreStr pairs, uint32_t id)
    {
        CoreStr lib;
        ((Module *)slot(&mods, id))->lib = valueOf(pairs, "lib", &lib);
    }

    void line(CoreStr pairs, uint32_t id)
    {
        Line x;
        CORE_UNUSED(id);
        x.type = LINE_ASSEMBLER;
        numberOf(pairs, "type", &x.type);
        if (numberOf(pairs, "file", &x.file) && numberOf(pairs, "line", &x.line) &&
            valueOf(pairs, "span", &x.spans)) {
            core_array_append(&lines, &x);
        }
    }

    void sym(CoreStr pairs, uint32_t id)
    {
        Sym    *x = (Sym *)slot(&syms, id);
        CoreStr type;
        valueOf(pairs, "name", &x->name);
        x->parent = NONE;
        x->seg = NONE;
        numberOf(pairs, "parent", &x->parent);
        numberOf(pairs, "seg", &x->seg);
        x->label = valueOf(pairs, "type", &type) && core_str_eq_cstr(type, "lab") &&
                   numberOf(pairs, "val", &x->value);
    }

    /* Each module of file `f`: lib, c; whether all are lib, any is c. */
    void modulesOf(const File &f, bool *allLib, bool *anyC)
    {
        CoreStr  list = f.mods;
        uint32_t m;
        *allLib = true;
        *anyC = false;
        while (nextId(&list, &m)) {
            const Module *x = find<Module>(&mods, m);
            *allLib = *allLib && x != NULL && x->lib;
            *anyC = *anyC || (x != NULL && x->c);
        }
    }

    void markC()
    {
        for (size_t i = 0; i < lines.count; i++) {
            const Line *l = CORE_ARRAY_AT(&lines, Line, i);
            const File *f = find<File>(&files, l->file);
            CoreStr     list;
            uint32_t    m;
            if (l->type != LINE_C || f == NULL) {
                continue;
            }
            list = f->mods;
            while (nextId(&list, &m)) {
                Module *x = find<Module>(&mods, m);
                if (x != NULL) {
                    x->c = true;
                }
            }
        }
    }

    void addLines()
    {
        for (size_t i = 0; i < lines.count; i++) {
            const Line *l = CORE_ARRAY_AT(&lines, Line, i);
            File       *f = find<File>(&files, l->file);
            CoreStr     list = l->spans;
            uint32_t    id;
            bool        allLib, anyC;
            if (f == NULL) {
                continue;
            }
            modulesOf(*f, &allLib, &anyC);
            if (l->type == LINE_MACRO || allLib || (l->type == LINE_ASSEMBLER && anyC)) {
                continue;
            }
            if (f->index < 0) {
                f->index = s.addFile(f->name.ptr, f->name.len);
            }
            while (nextId(&list, &id)) {
                const Span *x = find<Span>(&spans, id);
                const Seg  *seg = x != NULL ? find<Seg>(&segs, x->seg) : NULL;
                if (seg != NULL && x->size > 0) {
                    RdpAddress at = place(x->seg, seg->start + x->start);
                    s.addLine(f->index, (int)l->line, at, at.offset + x->size);
                }
            }
        }
    }

    void addNames()
    {
        for (size_t i = 0; i < syms.count; i++) {
            const Sym *x = CORE_ARRAY_AT(&syms, Sym, i);
            if (!x->label || x->value > 0xFFFFFFu || x->name.len == 0) {   /* 65816 */
                continue;
            }
            RdpAddress at = place(x->seg, x->value);
            const Sym *parent = find<Sym>(&syms, x->parent);
            if (parent != NULL) {
                CoreStrBuf name;
                core_strbuf_init(&name);
                core_strbuf_append_str(&name, parent->name);
                core_strbuf_append_str(&name, x->name);
                s.add(core_strbuf_cstr(&name), name.len, at);
                core_strbuf_fini(&name);
            } else {
                s.add(x->name.ptr, x->name.len, at);
            }
        }
    }
};

typedef void (Reader::*RecordReader)(CoreStr pairs, uint32_t id);

const struct {
    const char  *kind;
    RecordReader read;
} RECORDS[] = {
    { "file", &Reader::file }, { "line", &Reader::line }, { "mod", &Reader::mod },
    { "seg", &Reader::seg },   { "span", &Reader::span }, { "sym", &Reader::sym },
};

}   // namespace

bool ideReadCc65Debug(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    Reader  r(s);
    size_t  at = 0;
    CoreStr record;
    bool    versioned = false;
    while (core_str_next_line((const char *)data, size, &at, &record)) {
        const char *tab = (const char *)memchr(record.ptr, '\t', record.len);
        CoreStr     kind, pairs;
        uint32_t    id;
        if (tab == NULL) {
            continue;
        }
        kind = core_str_make(record.ptr, (size_t)(tab - record.ptr));
        pairs = core_str_make(tab + 1, record.len - kind.len - 1);
        if (core_str_eq_cstr(kind, "version")) {
            versioned = true;
            continue;
        }
        for (size_t i = 0; i < CORE_ARRAY_COUNT(RECORDS); i++) {
            if (core_str_eq_cstr(kind, RECORDS[i].kind) && numberOf(pairs, "id", &id) &&
                id < size) {
                (r.*RECORDS[i].read)(pairs, id);
            }
        }
    }
    if (!versioned) {
        why->set("not ld65's debug file (no version line)");
        return false;
    }
    r.findTrainer();
    r.markC();
    r.addLines();
    r.addNames();
    return true;
}
