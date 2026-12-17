/*
 * ide/debug/IDEElf.cpp - ELF images (see IDEElf.h).
 */
#include "ide/debug/IDEElf.h"

#include "core/array.h"

#include <stdlib.h>
#include <string.h>

enum {
    HEADER = 0x34,
    SYMBOL = 16,
    SHT_SYMTAB = 2,
    SHN_UNDEF = 0,
    SHN_LORESERVE = 0xFF00,
    STT_NOTYPE = 0,
    STT_SECTION = 3,
    STT_FILE = 4
};

uint32_t ideElfU32(const IDEElfImage &e, const uint8_t *p)
{
    return e.big ? (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]
                 : (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
}

unsigned ideElfU16(const IDEElfImage &e, const uint8_t *p)
{
    return e.big ? (unsigned)p[0] << 8 | p[1] : (unsigned)p[1] << 8 | p[0];
}

bool ideElfOpen(const uint8_t *data, size_t size, IDEElfImage *out, UIString *why)
{
    memset(out, 0, sizeof(*out));
    if (size < HEADER || memcmp(data, "\x7F" "ELF", 4) != 0 || data[4] != 1 ||
        (data[5] != 1 && data[5] != 2)) {
        why->set("not a 32-bit ELF image");
        return false;
    }
    out->data = data;
    out->size = size;
    out->big = data[5] == 2;
    out->machine = ideElfU16(*out, data + 0x12);
    out->entry = ideElfU32(*out, data + 0x18);
    out->sectionTable = ideElfU32(*out, data + 0x20);
    out->sectionSize = ideElfU16(*out, data + 0x2E);
    out->sections = ideElfU16(*out, data + 0x30);
    unsigned names = ideElfU16(*out, data + 0x32);
    if (out->sectionSize < 40 || names >= out->sections ||
        out->sectionTable + (size_t)out->sections * out->sectionSize > size) {
        why->set("a broken ELF header");
        return false;
    }
    out->names = ideElfU32(*out, data + out->sectionTable + names * out->sectionSize + 16);
    if (out->names >= size) {
        why->set("a broken ELF header");
        return false;
    }
    return true;
}

bool ideElfSection(const IDEElfImage &e, unsigned i, IDEElfSection *out)
{
    if (i >= e.sections) {
        return false;
    }
    const uint8_t *h = e.data + e.sectionTable + (size_t)i * e.sectionSize;
    uint32_t       name = ideElfU32(e, h);
    out->name = e.names + name < e.size ? (const char *)e.data + e.names + name : "";
    out->type = ideElfU32(e, h + 4);
    out->address = ideElfU32(e, h + 12);
    out->offset = ideElfU32(e, h + 16);
    out->size = ideElfU32(e, h + 20);
    out->link = ideElfU32(e, h + 24);
    out->entrySize = ideElfU32(e, h + 36);
    if (memchr(out->name, '\0', e.size - (size_t)(out->name - (const char *)e.data)) == NULL) {
        out->name = "";
    }
    return out->offset <= e.size && out->size <= e.size - out->offset;
}

bool ideElfFind(const IDEElfImage &e, const char *name, IDEElfSection *out)
{
    for (unsigned i = 0; i < e.sections; i++) {
        if (ideElfSection(e, i, out) && strcmp(out->name, name) == 0) {
            return true;
        }
    }
    return false;
}

static int compareU32(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

bool ideReadElfSymbols(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    IDEElfImage   e;
    IDEElfSection table, strings;
    if (!ideElfOpen(data, size, &e, why)) {
        return false;
    }
    unsigned i;
    for (i = 0; i < e.sections; i++) {
        if (ideElfSection(e, i, &table) && table.type == SHT_SYMTAB) {
            break;
        }
    }
    if (i == e.sections || !ideElfSection(e, table.link, &strings)) {
        why->set("the program has no symbols (linked with -s)");
        return false;
    }
    CoreArray typed;   /* uint32_t: the addresses of functions and data, sorted */
    core_array_init(&typed, sizeof(uint32_t));
    for (size_t at = 0; at + SYMBOL <= table.size; at += SYMBOL) {
        const uint8_t *sym = data + table.offset + at;
        uint32_t       value = ideElfU32(e, sym + 4);
        unsigned       type = sym[12] & 0x0F;
        if (type != STT_NOTYPE && type != STT_SECTION && type != STT_FILE) {   /* typed */
            core_array_append(&typed, &value);
        }
    }
    qsort(typed.data, typed.count, sizeof(uint32_t), compareU32);
    for (size_t at = 0; at + SYMBOL <= table.size; at += SYMBOL) {
        const uint8_t *sym = data + table.offset + at;
        uint32_t       name = ideElfU32(e, sym), value = ideElfU32(e, sym + 4);
        unsigned       type = sym[12] & 0x0F, section = ideElfU16(e, sym + 14);
        if (type == STT_SECTION || type == STT_FILE || section == SHN_UNDEF ||
            section >= SHN_LORESERVE || name >= strings.size ||
            (type == STT_NOTYPE &&
             bsearch(&value, typed.data, typed.count, sizeof(uint32_t), compareU32) != NULL)) {
            continue;   /* a label where a function or a variable is (the linker's) */
        }
        const char *text = (const char *)data + strings.offset + name;
        size_t      length = 0;
        while (name + length < strings.size && text[length] != '\0') {
            length++;
        }
        if (length == 0 || (length > 1 && text[0] == '.' && text[1] == 'L')) {
            continue;   /* the assembler's own labels */
        }
        RdpAddress where;
        memset(&where, 0, sizeof(where));
        where.offset = value;
        s.add(text, length, where);
    }
    core_array_fini(&typed);
    return true;
}
