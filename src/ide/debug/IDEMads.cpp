/*
 * ide/debug/IDEMads.cpp - MADS's label table and listing (see IDEMads.h).
 */
#include "ide/debug/IDEMads.h"

#include "core/alloc.h"
#include "core/str.h"
#include "plat/fs.h"

#include <ctype.h>
#include <string.h>

namespace {

enum {
    MOST_DEPTH = 16   /* icls within icls followed */
};

bool hex(char c)
{
    return isxdigit((unsigned char)c) != 0;
}

unsigned hexValue(char c)
{
    return isdigit((unsigned char)c) ? (unsigned)(c - '0') : (unsigned)((c | 0x20) - 'a' + 10);
}

/* The hex number at text[*i] (at least one digit), *i past it. */
bool hexNumber(CoreStr text, size_t *i, uint32_t *value)
{
    size_t start = *i;
    *value = 0;
    while (*i < text.len && hex(text.ptr[*i])) {
        *value = *value * 16 + hexValue(text.ptr[(*i)++]);
    }
    return *i > start;
}

bool startsWith(CoreStr text, const char *prefix)
{
    size_t n = strlen(prefix);
    return text.len >= n && memcmp(text.ptr, prefix, n) == 0;
}

/* A name MADS made itself: nameless labels ("SUB.0@", "?TMP"), or one starting with a digit. */
bool made(CoreStr name)
{
    return name.len == 0 || isdigit((unsigned char)name.ptr[0]) ||
           memchr(name.ptr, '@', name.len) != NULL || memchr(name.ptr, '?', name.len) != NULL;
}

/* The lines of a file as MADS lists them. */
uint32_t lineCount(const char *text, size_t size)
{
    uint32_t n = 0;
    for (size_t i = 0; i < size; i++) {
        n += text[i] == '\n';
    }
    return n + (size > 0 && text[size - 1] != '\n');
}

/* A line of the listing with a number. */
struct Record {
    int      line;
    bool     addressed;   /* it has an address (not a constant's value) */
    uint32_t address;
    unsigned bytes;
    bool     more;        /* it made more than it shows */
    CoreStr  text;        /* the source line */
};

/* `line` as a record; false for a header or anything else. */
bool recordOf(CoreStr line, Record *r)
{
    size_t   i = 0;
    uint32_t value;
    memset(r, 0, sizeof *r);
    while (i < line.len && line.ptr[i] == ' ') {
        i++;
    }
    if (i == line.len || !isdigit((unsigned char)line.ptr[i])) {
        return false;
    }
    while (i < line.len && isdigit((unsigned char)line.ptr[i])) {
        r->line = r->line * 10 + (line.ptr[i++] - '0');
    }
    if (i < line.len && line.ptr[i] == ' ') {
        i++;
    }
    if (i < line.len && line.ptr[i] == '=') {   /* a constant */
        r->text = core_str_make("", 0);
        return true;
    }
    if (startsWith(core_str_make(line.ptr + i, line.len - i), "FFFF> ")) {
        i += 6;
    }
    if (hexNumber(line, &i, &value)) {
        r->addressed = true;
        r->address = value;
        if (i < line.len && line.ptr[i] == '-') {   /* a block's first line: "2000-200B> " */
            i++;
            hexNumber(line, &i, &value);
            i += i < line.len && line.ptr[i] == '>';
        }
    }
    while (i + 2 < line.len && line.ptr[i] == ' ' && hex(line.ptr[i + 1]) &&
           hex(line.ptr[i + 2]) && (i + 3 == line.len || line.ptr[i + 3] == ' ' ||
                                    line.ptr[i + 3] == '\t')) {
        r->bytes++;
        i += 3;
    }
    if (i + 1 < line.len && line.ptr[i] == ' ' && line.ptr[i + 1] == '+') {
        r->more = true;
        i += 2;
    }
    while (i < line.len && (line.ptr[i] == '\t' || line.ptr[i] == ' ')) {
        i++;
    }
    r->text = core_str_make(line.ptr + i, line.len - i);
    return true;
}

/* A file being listed. */
struct Level {
    int      file;
    UIString path;
    uint32_t count;   /* its lines */
    int      last;    /* the last line listed */
};

struct Reader {
    IDESymbols &s;
    Level       levels[MOST_DEPTH];
    int         depth;
    int         files;     /* entered */
    bool        inMacro;   /* a macro's lines: its call's */
    int         callLine;
    bool        open;      /* a line made more bytes than it shows: up to the next */
    int         openFile, openLine;
    uint32_t    openAt;

    explicit Reader(IDESymbols &symbols)
        : s(symbols), depth(0), files(0), inMacro(false), callLine(0), open(false), openFile(0),
          openLine(0), openAt(0)
    {
    }

    /* Lists the file at `path` from the next line. */
    void enter(const char *path)
    {
        char  *data = NULL;
        size_t n = 0;
        if (depth == MOST_DEPTH) {
            return;
        }
        Level &l = levels[depth++];
        files++;
        l.file = s.addFile(path, strlen(path));
        l.path.set(path);
        l.last = 0;
        l.count = 0;
        if (plat_file_read_all(s.file(l.file).cStr(), &data, &n, NULL) == CORE_STATUS_OK) {
            l.count = lineCount(data, n);
            core_free(data);
        }
    }

    /* "Source: PATH": the file whose lines go on (the macro's or the .rept's lines end): one
     * being listed, or one included. */
    void source(CoreStr path)
    {
        int k;
        inMacro = false;
        if (core_str_eq(path, CORE_STR_LIT("REPT"))) {   /* numbered as the current file's */
            return;
        }
        for (k = depth - 1; k >= 0; k--) {
            if (core_str_eq(core_str_from_cstr(levels[k].path.cStr()), path)) {
                depth = k + 1;
                return;
            }
        }
        UIString name(path.ptr, path.len);
        enter(name.cStr());
    }

    /* Record `r` of the current file (`line` of `file`): its code. */
    void code(const Record &r, int file, int line)
    {
        if (open && r.addressed) {
            uint32_t end = r.address > openAt ? r.address : openAt + 1;
            s.addLine(openFile, openLine, place(openAt), end);
            open = false;
        }
        if (!r.addressed || r.bytes == 0 || r.address > 0xFFFFu) {
            return;
        }
        if (r.more) {
            open = true;
            openFile = file, openLine = line, openAt = r.address;
        } else {
            s.addLine(file, line, place(r.address), r.address + r.bytes);
        }
    }

    static RdpAddress place(uint32_t address)
    {
        RdpAddress a;
        memset(&a, 0, sizeof(a));
        a.offset = address;
        return a;
    }

    void read(const char *text, size_t size)
    {
        size_t  at = 0;
        CoreStr line;
        Record  r;
        while (core_str_next_line(text, size, &at, &line)) {
            if (startsWith(line, "Source: ")) {
                source(core_str_trim(core_str_make(line.ptr + 8, line.len - 8)));
                continue;
            }
            if (startsWith(line, "Macro: ")) {
                if (!inMacro && depth > 0) {
                    callLine = levels[depth - 1].last;
                }
                inMacro = true;
                continue;
            }
            if (depth == 0 || !recordOf(line, &r)) {
                continue;
            }
            if (inMacro) {
                code(r, levels[depth - 1].file, callLine);
                continue;
            }
            while (depth > 1 && (r.line < levels[depth - 1].last ||
                                 (uint32_t)r.line > levels[depth - 1].count)) {
                depth--;   /* not the included file's: back in its includer */
            }
            Level &top = levels[depth - 1];
            top.last = r.line;
            code(r, top.file, r.line);
            while (depth > 1 && (uint32_t)levels[depth - 1].last >= levels[depth - 1].count) {
                depth--;   /* an included file's last line: its includer's lines go on */
            }
        }
        if (open) {
            s.addLine(openFile, openLine, place(openAt), openAt + 1);
        }
    }
};

}   // namespace

bool ideReadMadsLabels(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    const char *text = (const char *)data;
    size_t      at = 0;
    CoreStr     line;
    bool        table = false;
    while (core_str_next_line(text, size, &at, &line)) {
        size_t   i = 0;
        uint32_t bank, value;
        if (!table) {
            table = startsWith(line, "Label table:");
            continue;
        }
        if (!hexNumber(line, &i, &bank) || i >= line.len || line.ptr[i++] != '\t' ||
            !hexNumber(line, &i, &value) || i >= line.len || line.ptr[i++] != '\t') {
            continue;
        }
        CoreStr name = core_str_trim(core_str_make(line.ptr + i, line.len - i));
        if (!made(name) && value <= 0xFFFFu) {
            RdpAddress a;
            memset(&a, 0, sizeof(a));
            a.offset = value;
            s.add(name.ptr, name.len, a);
        }
    }
    if (!table) {
        why->set("not a label table of MADS");
    }
    s.setCaseless();
    return table;
}

bool ideReadMadsListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    Reader r(s);
    r.read((const char *)data, size);
    if (r.files == 0) {
        why->set("not a listing of MADS");
    }
    return r.files > 0;
}
