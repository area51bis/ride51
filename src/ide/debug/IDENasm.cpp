#include "ide/debug/IDENasm.h"

#include "core/path.h"

#include <stdlib.h>
#include <string.h>

/* The lines of `data`, one at a time. */
struct LineReader {
    const char *data;
    size_t      size, at;

    bool next(CoreStr *line)
    {
        if (at >= size) {
            return false;
        }
        size_t end = at;
        while (end < size && data[end] != '\n') {
            end++;
        }
        size_t stop = end > at && data[end - 1] == '\r' ? end - 1 : end;
        *line = core_str_make(data + at, stop - at);
        at = end + 1;
        return true;
    }
};

static CoreStr trim(CoreStr s)
{
    while (s.len > 0 && (s.ptr[0] == ' ' || s.ptr[0] == '\t')) {
        s.ptr++, s.len--;
    }
    while (s.len > 0 && (s.ptr[s.len - 1] == ' ' || s.ptr[s.len - 1] == '\t')) {
        s.len--;
    }
    return s;
}

static bool startsWith(CoreStr s, const char *prefix)
{
    size_t n = strlen(prefix);
    return s.len >= n && strncmp(s.ptr, prefix, n) == 0;
}

/* A hex number at the start of `s` (moved past it and the blanks after); false if none. */
static bool hexWord(CoreStr *s, uint64_t *out)
{
    size_t i = 0;
    *out = 0;
    while (i < s->len) {
        char c = (char)(s->ptr[i] | 0x20);
        int  d = s->ptr[i] >= '0' && s->ptr[i] <= '9' ? s->ptr[i] - '0'
                 : c >= 'a' && c <= 'f'               ? c - 'a' + 10
                                                      : -1;
        if (d < 0) {
            break;
        }
        *out = *out << 4 | (uint64_t)d;
        i++;
    }
    if (i == 0) {
        return false;
    }
    s->ptr += i, s->len -= i;
    *s = trim(*s);
    return true;
}

/* ---- The map ------------------------------------------------------------------------- */

bool ideReadNasmMap(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    LineReader r = { (const char *)data, size, 0 };
    CoreStr    line;
    enum { NONE, SUMMARY, SYMBOLS } part = NONE;
    bool       sections = false;
    while (r.next(&line)) {
        CoreStr t = trim(line);
        if (startsWith(t, "Source file:")) {
            CoreStr name = trim(core_str_make(t.ptr + 12, t.len - 12));
            s.setMainSource(UIString(name.ptr, name.len).cStr());
        } else if (startsWith(t, "-- Sections (summary)")) {
            part = SUMMARY;
        } else if (startsWith(t, "-- Symbols")) {
            part = SYMBOLS;
        } else if (part == SYMBOLS && startsWith(t, "---- Section ")) {
            sections = true;   /* the labels of a section follow: Real, Virtual, Name */
        } else if (part == SYMBOLS && startsWith(t, "---- No Section")) {
            sections = false;   /* constants (equ): not addresses */
        } else if (startsWith(t, "--")) {
            part = NONE;
        } else if (part == SUMMARY || (part == SYMBOLS && sections)) {
            uint64_t a, b, c, d;
            CoreStr  rest = t;
            RdpAddress at;
            memset(&at, 0, sizeof(at));
            if (part == SUMMARY && hexWord(&rest, &a) && hexWord(&rest, &b) &&
                hexWord(&rest, &c) && hexWord(&rest, &d)) {
                CoreStr klass = rest;   /* class, then the name */
                size_t  k = 0;
                while (k < klass.len && klass.ptr[k] != ' ') {
                    k++;
                }
                CoreStr name = trim(core_str_make(klass.ptr + k, klass.len - k));
                at.offset = b;
                s.addSection(UIString(name.ptr, name.len).cStr(), at);
            } else if (part == SYMBOLS && hexWord(&rest, &a) && hexWord(&rest, &b) &&
                       rest.len > 0) {
                at.offset = a;
                s.add(rest.ptr, rest.len, at);
            }
        }
    }
    if (s.mainSource()[0] == '\0') {
        why->set("not NASM's map");
        return false;
    }
    return true;
}

/* ---- The listing ---------------------------------------------------------------------- */

enum { LINE_COLUMN = 6, ADDRESS_COLUMN = 7, BYTES_COLUMN = 16, DEPTH_COLUMN = 36,
       SOURCE_COLUMN = 40, MAX_DEPTH = 32 };

/* How many bytes the listing's bytes field says: hex pairs (relocations in [] and () too),
 * times "<rep Nh>"; *more when it goes on in the next line ('-'). */
static uint64_t byteCount(CoreStr field, bool *more)
{
    uint64_t digits = 0, times = 1;
    size_t   i;
    *more = false;
    for (i = 0; i < field.len; i++) {
        char c = field.ptr[i];
        if (c == '<' && field.len - i > 5 && strncmp(field.ptr + i, "<rep ", 5) == 0) {
            CoreStr n = core_str_make(field.ptr + i + 5, field.len - i - 5);
            hexWord(&n, &times);
            break;
        }
        if (c == '-' && i + 1 == field.len) {
            *more = true;
        } else if ((c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'f')) {
            digits++;
        }
    }
    return digits / 2 * times;
}

/* The file `name` of an %include, beside `from` unless absolute. */
static void includedPath(const char *from, CoreStr name, UIString *out)
{
    CoreStrBuf path;
    core_strbuf_init(&path);
    if (!core_path_is_absolute(name)) {
        core_strbuf_append_str(&path, core_path_parent(core_str_from_cstr(from)));
    }
    core_path_append(&path, name);
    core_path_normalize(&path);
    out->set(core_strbuf_cstr(&path));
    core_strbuf_fini(&path);
}

/* The name `text` (after %include) gives: within quotes or <>. */
static bool includeName(CoreStr text, CoreStr *name)
{
    char close;
    if (text.len < 2) {
        return false;
    }
    close = text.ptr[0] == '"' ? '"' : text.ptr[0] == '\'' ? '\'' : text.ptr[0] == '<' ? '>' : 0;
    if (close == 0) {
        return false;
    }
    for (size_t i = 1; i < text.len; i++) {
        if (text.ptr[i] == close) {
            *name = core_str_make(text.ptr + 1, i - 1);
            return true;
        }
    }
    return false;
}

/* Lowercase word `word` begins `text` and ends there or at a blank. */
static bool keyword(CoreStr text, const char *word, CoreStr *rest)
{
    size_t n = strlen(word);
    if (text.len < n || !core_str_eq_nocase(core_str_make(text.ptr, n), core_str_from_cstr(word)) ||
        (text.len > n && text.ptr[n] != ' ' && text.ptr[n] != '\t')) {
        return false;
    }
    *rest = trim(core_str_make(text.ptr + n, text.len - n));
    return true;
}

struct ListingState {
    IDESymbols &s;
    int         files[MAX_DEPTH];     /* the file at each depth (-1: a macro's lines) */
    int         lines[MAX_DEPTH];     /* the line read last at each depth */
    UIString    paths[MAX_DEPTH];
    int         pendingFile;          /* an %include just read: its file, for depth + 1 */
    UIString    pendingPath;
    UIString    section;
    int         depth;
    /* the entry being made (continuations add to it) */
    bool        open;
    int         openFile, openLine;
    RdpAddress  openAt;
    uint64_t    openEnd;

    void flush()
    {
        if (open && openEnd > openAt.offset) {
            s.addLine(openFile, openLine, openAt, openEnd);
        }
        open = false;
    }
    /* The file and line code at `depth`, line `line` belongs to. */
    bool attribute(int lineDepth, int line, int *file, int *at)
    {
        if (lineDepth >= MAX_DEPTH) {
            return false;
        }
        if (lineDepth > depth) {   /* deeper: an %include's file, or a macro's lines */
            for (int d = depth + 1; d <= lineDepth; d++) {
                files[d] = d == depth + 1 && pendingFile >= 0 ? pendingFile : -1;
                paths[d] = d == depth + 1 && pendingFile >= 0 ? pendingPath : paths[depth];
                lines[d] = 0;
            }
            pendingFile = -1;
        }
        depth = lineDepth;
        lines[depth] = line;
        for (int d = depth; d >= 0; d--) {   /* a macro's: the line that called it */
            if (files[d] >= 0) {
                *file = files[d];
                *at = lines[d];
                return true;
            }
        }
        return false;
    }
};

bool ideReadNasmListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    LineReader   r = { (const char *)data, size, 0 };
    CoreStr      text;
    ListingState st = { s, { 0 }, { 0 }, {}, -1, UIString(), UIString(".text"), 0, false, 0, 0,
                        RdpAddress(), 0 };
    if (s.mainSource()[0] == '\0') {
        why->set("NASM's listing is read after its map");
        return false;
    }
    st.paths[0].set(s.mainSource());
    st.files[0] = s.addFile(s.mainSource(), strlen(s.mainSource()));
    while (r.next(&text)) {
        if (text.len < LINE_COLUMN || text.ptr[LINE_COLUMN - 1] < '0' ||
            text.ptr[LINE_COLUMN - 1] > '9') {
            continue;
        }
        int      number = atoi(UIString(text.ptr, LINE_COLUMN).cStr());
        CoreStr  addressField = text.len > ADDRESS_COLUMN + 8
                                    ? core_str_make(text.ptr + ADDRESS_COLUMN, 8)
                                    : core_str_make("", 0);
        CoreStr  bytesField = text.len > BYTES_COLUMN
                                  ? trim(core_str_make(text.ptr + BYTES_COLUMN,
                                                       CORE_MIN(text.len, (size_t)DEPTH_COLUMN) -
                                                           BYTES_COLUMN))
                                  : core_str_make("", 0);
        int      lineDepth = 0;
        CoreStr  source = core_str_make("", 0), rest;
        uint64_t offset;
        bool     hasAddress = hexWord(&addressField, &offset), more = false;
        if (text.len > DEPTH_COLUMN && text.ptr[DEPTH_COLUMN] == '<') {
            lineDepth = atoi(UIString(text.ptr + DEPTH_COLUMN + 1, 3).cStr());
        }
        if (text.len > SOURCE_COLUMN) {
            source = trim(core_str_make(text.ptr + SOURCE_COLUMN, text.len - SOURCE_COLUMN));
        }
        if (hasAddress && source.len == 0 && st.open && number == st.openLine) {
            st.openEnd += byteCount(bytesField, &more);   /* bytes going on */
            continue;
        }
        st.flush();
        int file, line;
        if (!st.attribute(lineDepth, number, &file, &line)) {
            continue;
        }
        if (keyword(source, "%include", &rest)) {
            CoreStr name;
            if (includeName(rest, &name)) {
                includedPath(st.paths[st.depth].cStr(), name, &st.pendingPath);
                st.pendingFile = s.addFile(st.pendingPath.cStr(), st.pendingPath.length());
            }
            continue;
        }
        if (keyword(source, "section", &rest) || keyword(source, "segment", &rest) ||
            keyword(source, "[section", &rest) || keyword(source, "[segment", &rest)) {
            size_t k = 0;
            while (k < rest.len && rest.ptr[k] != ' ' && rest.ptr[k] != ']') {
                k++;
            }
            st.section.set(rest.ptr, k);
            continue;
        }
        if (!hasAddress) {
            continue;
        }
        uint64_t   count = byteCount(bytesField, &more);
        RdpAddress start;
        memset(&start, 0, sizeof(start));
        s.sectionStart(st.section.cStr(), &start);
        if (count == 0) {
            continue;
        }
        st.open = true;
        st.openFile = file;
        st.openLine = line;
        st.openAt = start;
        st.openAt.offset += offset;
        st.openEnd = st.openAt.offset + count;
    }
    st.flush();
    return true;
}
