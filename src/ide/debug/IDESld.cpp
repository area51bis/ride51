/*
 * ide/debug/IDESld.cpp - SjASMPlus's SLD file (see IDESld.h).
 */
#include "ide/debug/IDESld.h"

#include "core/alloc.h"
#include "core/str.h"

#include <stdlib.h>
#include <string.h>

enum { FIELD_FILE, FIELD_LINE, FIELD_DEF_FILE, FIELD_DEF_LINE, FIELD_PAGE, FIELD_VALUE,
       FIELD_KIND, FIELD_DATA, FIELD_COUNT };

enum { MOST_INSTRUCTION = 4 };   /* bytes */

/* An instruction seen: its line, until the ends are known. */
struct SldStep {
    int        file, line;
    RdpAddress at;
};

static int compareSteps(const void *a, const void *b)
{
    const RdpAddress &x = ((const SldStep *)a)->at, &y = ((const SldStep *)b)->at;
    if (x.space != y.space || x.segment != y.segment) {
        return x.space != y.space ? (x.space < y.space ? -1 : 1)
                                  : (x.segment < y.segment ? -1 : 1);
    }
    return x.offset < y.offset ? -1 : x.offset > y.offset ? 1 : 0;
}

/* The fields of a line (the last one takes the rest); how many. */
static int splitFields(CoreStr line, CoreStr fields[FIELD_COUNT])
{
    int    n = 0;
    size_t start = 0, i;
    for (i = 0; i <= line.len && n < FIELD_COUNT; i++) {
        if (i == line.len || (line.ptr[i] == '|' && n < FIELD_COUNT - 1)) {
            fields[n++] = core_str_make(line.ptr + start, i - start);
            start = i + 1;
        }
    }
    return n;
}

static bool numberOf(CoreStr text, long *out)
{
    char  buf[24];
    char *end;
    if (text.len == 0 || text.len >= sizeof buf) {
        return false;
    }
    memcpy(buf, text.ptr, text.len);
    buf[text.len] = '\0';
    *out = strtol(buf, &end, 10);
    return *end == '\0';
}

/* The device's pages (the Z record's "pages.size:16384,pages.count:8,..."): the target's
 * banks when the device has more memory than the CPU sees and the target banks that memory
 * in pages of that size, else none (the CPU's addresses). */
static long keyNumber(CoreStr data, const char *key)
{
    size_t n = strlen(key), i;
    for (i = 0; i + n < data.len; i++) {
        if (memcmp(data.ptr + i, key, n) == 0 && data.ptr[i + n] == ':') {
            return strtol(data.ptr + i + n + 1, NULL, 10);   /* (ends at the ',') */
        }
    }
    return 0;
}

static IDEBankSpace readPages(const IDESymbols &s, CoreStr data)
{
    long         size = keyNumber(data, "pages.size"), count = keyNumber(data, "pages.count");
    unsigned     bits = 0;
    IDEBankSpace none;
    while (bits < 24 && (1L << bits) < size) {
        bits++;
    }
    if (size > 0 && (1L << bits) == size && count * size > 0x10000L) {
        return s.bankSpace("bank", bits);
    }
    none.space = -1;
    none.pageBits = 16;
    none.offsetBits = 0;
    return none;
}

/* Where a record's value is: in its page, when the pages are the target's banks. */
static RdpAddress placeOf(const IDEBankSpace &pages, CoreStr page, long value)
{
    RdpAddress where;
    long       number;
    if (pages.space >= 0 && numberOf(page, &number) && number >= 0) {
        return pages.place((uint32_t)number, (uint64_t)value);
    }
    memset(&where, 0, sizeof(where));
    where.offset = (uint64_t)value;
    return where;
}

/* Whether `text` holds `word`. */
static bool holds(CoreStr text, const char *word)
{
    size_t n = strlen(word), i;
    for (i = 0; i + n <= text.len; i++) {
        if (memcmp(text.ptr + i, word, n) == 0) {
            return true;
        }
    }
    return false;
}

/* A label's name from "module,name,local,flags": "module.name.local"; false for a
 * constant (+equ) or none. */
static bool labelName(CoreStr data, UIString *out)
{
    CoreStr    part[4];
    CoreStrBuf name;
    size_t     start = 0, i;
    int        n = 0;
    for (i = 0; i <= data.len && n < 4; i++) {
        if (i == data.len || (data.ptr[i] == ',' && n < 3)) {   /* the flags: the rest */
            part[n++] = core_str_make(data.ptr + start, i - start);
            start = i + 1;
        }
    }
    if (n < 2 || part[1].len == 0 || (n > 3 && holds(part[3], "+equ"))) {
        return false;
    }
    core_strbuf_init(&name);
    for (i = 0; i < 3 && (int)i < n; i++) {
        if (part[i].len == 0) {
            continue;
        }
        if (name.len > 0) {
            core_strbuf_append_char(&name, '.');
        }
        core_strbuf_append_str(&name, part[i]);
    }
    out->set(core_strbuf_cstr(&name), name.len);
    core_strbuf_fini(&name);
    return true;
}

bool ideReadSld(IDESymbols &s, const uint8_t *data, size_t size, UIString *why)
{
    const char  *text = (const char *)data;
    size_t       at = 0;
    CoreArray    steps;
    UIStringList files;
    bool         versioned = false;
    IDEBankSpace pages = readPages(s, core_str_make("", 0));
    core_array_init(&steps, sizeof(SldStep));
    CoreStr      line;
    while (core_str_next_line(text, size, &at, &line)) {
        CoreStr f[FIELD_COUNT];
        long    number, value;
        if (core_str_starts_with(line, CORE_STR_LIT("|SLD.data.version|"))) {
            versioned = true;
            continue;
        }
        if (splitFields(line, f) < FIELD_COUNT || f[FIELD_KIND].len != 1) {
            continue;
        }
        if (f[FIELD_KIND].ptr[0] == 'Z') {   /* the device */
            pages = readPages(s, f[FIELD_DATA]);
            continue;
        }
        if (!numberOf(f[FIELD_VALUE], &value) || value < 0 || value > 0xFFFF) {
            continue;
        }
        RdpAddress where = placeOf(pages, f[FIELD_PAGE], value);
        if (f[FIELD_KIND].ptr[0] == 'T' && numberOf(f[FIELD_LINE], &number) && number > 0) {
            SldStep step;
            step.file = s.addFile(f[FIELD_FILE].ptr, f[FIELD_FILE].len);
            step.line = (int)number;
            step.at = where;
            core_array_append(&steps, &step);
        } else if (f[FIELD_KIND].ptr[0] == 'L') {
            UIString name;
            if (labelName(f[FIELD_DATA], &name)) {
                s.add(name.cStr(), name.length(), where);
            }
        }
    }
    if (!versioned) {
        why->set("not SjASMPlus's SLD data (no version line)");
        core_array_fini(&steps);
        return false;
    }
    qsort(steps.data, steps.count, sizeof(SldStep), compareSteps);
    for (size_t i = 0; i < steps.count; i++) {
        const SldStep *step = CORE_ARRAY_AT(&steps, SldStep, i);
        const SldStep *next = i + 1 < steps.count ? CORE_ARRAY_AT(&steps, SldStep, i + 1) : NULL;
        uint64_t       end = step->at.offset + MOST_INSTRUCTION;
        if (next != NULL && next->at.space == step->at.space &&
            next->at.segment == step->at.segment && next->at.offset < end) {
            end = next->at.offset;
        }
        if (end == step->at.offset) {
            continue;                                   /* the same address twice */
        }
        s.addLine(step->file, step->line, step->at, end);
    }
    core_array_fini(&steps);
    return true;
}
