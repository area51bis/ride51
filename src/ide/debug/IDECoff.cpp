/*
 * ide/debug/IDECoff.cpp - DJGPP's COFF-GO32 programs (see IDECoff.h).
 */
#include "ide/debug/IDECoff.h"

#include <stdio.h>
#include <string.h>

enum {
    COFF_I386 = 0x014C,
    FILE_HEADER = 20,
    SECTION_HEADER = 40,
    SYMBOL = 18,
    CLASS_EXTERNAL = 2,
    CLASS_STATIC = 3
};

static uint32_t u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned u16(const uint8_t *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

/* Where the stub ends: an MZ header's size in pages, the last one partly used. */
static size_t stubSize(const uint8_t *data, size_t size)
{
    if (size < 0x1C || data[0] != 'M' || data[1] != 'Z') {
        return 0;
    }
    size_t pages = u16(data + 4), last = u16(data + 2);
    return pages * 512u - (last != 0 ? 512u - last : 0);
}

bool ideCoffOpen(const uint8_t *data, size_t size, IDECoffImage *out, UIString *why)
{
    memset(out, 0, sizeof(*out));
    size_t start = stubSize(data, size);
    if (start + FILE_HEADER > size || u16(data + start) != COFF_I386) {
        why->set("not a COFF program (DJGPP's)");
        return false;
    }
    const uint8_t *h = data + start;
    unsigned       optional = u16(h + 16);
    out->data = data;
    out->size = size;
    out->start = start;
    out->sections = u16(h + 2);
    out->sectionTable = start + FILE_HEADER + optional;
    if (optional >= 28) {
        out->entry = u32(h + FILE_HEADER + 16);
    }
    if (out->sectionTable + (size_t)out->sections * SECTION_HEADER > size) {
        why->set("a broken COFF header");
        return false;
    }
    uint32_t symbols = u32(h + 8), count = u32(h + 12);
    if (symbols != 0 && start + symbols + (uint64_t)count * SYMBOL + 4 <= size) {
        out->symbols = start + symbols;
        out->symbolCount = count;
        out->strings = out->symbols + (size_t)count * SYMBOL;
    }
    return true;
}

/* A name of 8 bytes in place, or "/n": at n in the string table. */
static void sectionName(const IDECoffImage &c, const uint8_t *raw, char *out, size_t max)
{
    size_t n = 0;
    if (raw[0] == '/' && c.strings != 0) {
        unsigned long at = 0;
        char text[9];
        memcpy(text, raw + 1, 7);
        text[7] = '\0';
        sscanf(text, "%lu", &at);
        const char *s = (const char *)c.data + c.strings + at;
        while (c.strings + at + n < c.size && s[n] != '\0' && n + 1 < max) {
            out[n] = s[n];
            n++;
        }
    } else {
        while (n < 8 && raw[n] != '\0' && n + 1 < max) {
            out[n] = (char)raw[n];
            n++;
        }
    }
    out[n] = '\0';
}

bool ideCoffSection(const IDECoffImage &c, unsigned i, IDECoffSection *out)
{
    if (i >= c.sections) {
        return false;
    }
    const uint8_t *h = c.data + c.sectionTable + (size_t)i * SECTION_HEADER;
    sectionName(c, h, out->name, sizeof(out->name));
    out->address = u32(h + 12);
    out->size = u32(h + 16);
    out->flags = u32(h + 36);
    uint32_t at = u32(h + 20);
    out->offset = at != 0 && c.start + at + (uint64_t)out->size <= c.size ? c.start + at : 0;
    return true;
}

bool ideCoffFind(const IDECoffImage &c, const char *name, IDECoffSection *out)
{
    for (unsigned i = 0; ideCoffSection(c, i, out); i++) {
        if (strcmp(out->name, name) == 0) {
            return true;
        }
    }
    return false;
}

bool ideReadCoffSymbols(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    IDECoffImage c;
    if (!ideCoffOpen(data, size, &c, why)) {
        return false;
    }
    if (c.symbols == 0) {
        why->set("the program has no symbols (linked with -s)");
        return false;
    }
    for (unsigned i = 0; i < c.symbolCount; i++) {
        const uint8_t *e = data + c.symbols + (size_t)i * SYMBOL;
        int            section = (int16_t)u16(e + 12);
        unsigned       cls = e[16], aux = e[17];
        const char    *name;
        size_t         length = 0;
        char           shortName[9];
        if (u32(e) == 0) {   /* in the string table */
            size_t at = c.strings + u32(e + 4);
            name = at < size ? (const char *)data + at : "";
            while (at + length < size && name[length] != '\0') {
                length++;
            }
        } else {
            memcpy(shortName, e, 8);
            shortName[8] = '\0';
            name = shortName;
            length = strlen(shortName);
        }
        i += aux;
        if ((cls != CLASS_EXTERNAL && cls != CLASS_STATIC) || section < 1 || length == 0 ||
            name[0] == '.') {
            continue;   /* sections, files, undefined and absolute names */
        }
        if (name[0] == '_' && length > 1) {   /* C's names as C writes them */
            name++;
            length--;
        }
        RdpAddress at;
        memset(&at, 0, sizeof(at));
        at.offset = u32(e + 8);
        s.add(name, length, at);
    }
    return true;
}
