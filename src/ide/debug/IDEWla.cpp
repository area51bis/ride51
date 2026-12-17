/*
 * ide/debug/IDEWla.cpp - WLA-DX's symbol file and listing (IDEWla.h).
 */
#include "ide/debug/IDEWla.h"

#include "core/str.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

namespace {

enum {
    MOST_LINE = 255,
    NUMBER_END = 5,      /* a listing's line: its number in columns 0-4 */
    FIELDS_AT = 6,       /* .BASE, bank, slot, address, offset: 4 hex digits and a space */
    FIELD_SIZE = 5,
    FIELD_COUNT = 5,
    BYTES_AT = 33,       /* its bytes, up to SOURCE_AT */
    SOURCE_AT = 65
};

/* ---- The symbol file ---- */

/* "c0:1f8d main": a label, but not a section's bounds that WLA-DX makes. */
void readLabel(IDESymbols &s, CoreStr line)
{
    char     text[MOST_LINE + 1];
    unsigned bank, address;
    int      past = 0;
    if (line.len == 0 || line.len > MOST_LINE || line.ptr[0] == ';') {
        return;
    }
    memcpy(text, line.ptr, line.len);
    text[line.len] = '\0';
    if (sscanf(text, "%x:%x %n", &bank, &address, &past) != 2 || past == 0 || bank > 0xFFu ||
        address > 0xFFFFu) {
        return;
    }
    CoreStr name = core_str_trim(core_str_make(line.ptr + past, line.len - (size_t)past));
    if (name.len == 0 || core_str_starts_with(name, CORE_STR_LIT("SECTIONSTART_")) ||
        core_str_starts_with(name, CORE_STR_LIT("SECTIONEND_"))) {
        return;
    }
    RdpAddress at;
    memset(&at, 0, sizeof(at));
    at.offset = (uint64_t)bank << 16 | address;
    s.add(name.ptr, name.len, at);
}

/* ---- The listing ---- */

bool hex(char c)
{
    return isxdigit((unsigned char)c) != 0;
}

unsigned hexValue(char c)
{
    return isdigit((unsigned char)c) ? (unsigned)(c - '0') : (unsigned)((c | 0x20) - 'a' + 10);
}

/* The 4 hex digits at text.ptr[at]. */
bool field(CoreStr text, size_t at, unsigned *value)
{
    *value = 0;
    if (at + 4 > text.len || (at + 4 < text.len && text.ptr[at + 4] != ' ')) {
        return false;
    }
    for (size_t i = at; i < at + 4; i++) {
        if (!hex(text.ptr[i])) {
            return false;
        }
        *value = *value * 16u + hexValue(text.ptr[i]);
    }
    return true;
}

/* How many bytes ("%02X " each) from text.ptr[from] up to `to`. */
unsigned bytesIn(CoreStr text, size_t from, size_t to)
{
    unsigned n = 0;
    to = to < text.len ? to : text.len;
    while (from + 2 <= to && hex(text.ptr[from]) && hex(text.ptr[from + 1]) &&
           (from + 2 == text.len || text.ptr[from + 2] == ' ')) {
        n++;
        from += 3;
    }
    return n;
}

/* A line that made bytes: its number, the CPU's address and its bytes on it. */
bool numbered(CoreStr text, int *line, uint32_t *at, unsigned *bytes)
{
    unsigned f[FIELD_COUNT];
    size_t   i = 0;
    *line = 0;
    if (text.len < FIELDS_AT + FIELD_COUNT * FIELD_SIZE || text.ptr[NUMBER_END] != ' ') {
        return false;
    }
    while (i < NUMBER_END && text.ptr[i] == ' ') {
        i++;
    }
    if (i == NUMBER_END) {
        return false;
    }
    for (; i < NUMBER_END; i++) {
        if (!isdigit((unsigned char)text.ptr[i])) {
            return false;
        }
        *line = *line * 10 + (text.ptr[i] - '0');
    }
    for (i = 0; i < FIELD_COUNT; i++) {
        if (!field(text, FIELDS_AT + i * FIELD_SIZE, &f[i])) {
            return false;
        }
    }
    *at = (uint32_t)((f[0] + f[1]) & 0xFFu) << 16 | f[3];   /* (.BASE + bank) << 16 | address */
    *bytes = bytesIn(text, BYTES_AT, SOURCE_AT);
    return *line > 0;
}

/* The lines read so far: the file's name, and the line whose bytes are still being counted. */
struct Listing {
    IDESymbols &s;
    CoreStr     name;
    int         file;    /* name's in the symbols, -1 until it has a line */
    int         line;    /* 0: none */
    uint32_t    at;
    unsigned    bytes;
    unsigned    files;

    explicit Listing(IDESymbols &symbols)
        : s(symbols), file(-1), line(0), at(0), bytes(0), files(0)
    {
        name = core_str_make("", 0);
    }

    void flush()
    {
        if (line > 0 && bytes > 0 && name.len > 0) {
            RdpAddress a;
            if (file < 0) {
                file = s.addFile(name.ptr, name.len);
            }
            memset(&a, 0, sizeof(a));
            a.offset = at;
            s.addLine(file, line, a, (uint64_t)at + bytes);
        }
        line = 0;
    }

    void read(CoreStr text)
    {
        static const CoreStr MARK = CORE_STR_LIT("; --- file: ");
        static const CoreStr MARK_END = CORE_STR_LIT(" ---");
        int      number;
        uint32_t address;
        unsigned n;
        if (core_str_starts_with(text, MARK)) {
            flush();
            CoreStr rest = core_str_make(text.ptr + MARK.len, text.len - MARK.len);
            if (rest.len >= MARK_END.len &&
                memcmp(rest.ptr + rest.len - MARK_END.len, MARK_END.ptr, MARK_END.len) == 0) {
                rest.len -= MARK_END.len;
            }
            name = rest;
            file = -1;
            files++;
        } else if (numbered(text, &number, &address, &n)) {
            flush();
            line = number;
            at = address;
            bytes = n;
        } else if (line > 0) {
            bytes += bytesIn(text, 0, text.len);   /* its bytes past ten */
        }
    }
};

} // namespace

bool ideReadWlaSymbols(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    const char *text = (const char *)data;
    size_t      at = 0;
    CoreStr     line;
    bool        labels = false, inLabels = false;
    while (core_str_next_line(text, size, &at, &line)) {
        line = core_str_trim(line);
        if (line.len > 0 && line.ptr[0] == '[') {
            inLabels = core_str_eq(line, CORE_STR_LIT("[labels]"));
            labels = labels || inLabels;
        } else if (inLabels) {
            readLabel(s, line);
        }
    }
    if (!labels) {
        why->set("not a symbol file of WLA-DX (no [labels])");
    }
    return labels;
}

bool ideReadWlaListing(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    const char *text = (const char *)data;
    size_t      at = 0;
    CoreStr     line;
    Listing     listing(s);
    while (core_str_next_line(text, size, &at, &line)) {
        listing.read(line);
    }
    listing.flush();
    if (listing.files == 0) {
        why->set("not a listing of wlalink (no \"; --- file:\")");
    }
    return listing.files > 0;
}
