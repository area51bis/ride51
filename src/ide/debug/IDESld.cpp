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
    int      file, line;
    uint64_t at;
};

static int compareSteps(const void *a, const void *b)
{
    const SldStep *x = (const SldStep *)a, *y = (const SldStep *)b;
    return x->at < y->at ? -1 : x->at > y->at ? 1 : 0;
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

    core_array_init(&steps, sizeof(SldStep));
    while (at < size) {
        const char *nl = (const char *)memchr(text + at, '\n', size - at);
        size_t      len = nl ? (size_t)(nl - (text + at)) : size - at;
        CoreStr     line = core_str_make(text + at, len > 0 && text[at + len - 1] == '\r'
                                                         ? len - 1 : len);
        CoreStr     f[FIELD_COUNT];
        long        number, value;
        at += len + 1;
        if (core_str_starts_with(line, CORE_STR_LIT("|SLD.data.version|"))) {
            versioned = true;
            continue;
        }
        if (splitFields(line, f) < FIELD_COUNT || f[FIELD_KIND].len != 1 ||
            !numberOf(f[FIELD_VALUE], &value) || value < 0 || value > 0xFFFF) {
            continue;
        }
        RdpAddress where;
        memset(&where, 0, sizeof(where));
        where.offset = (uint64_t)value;
        if (f[FIELD_KIND].ptr[0] == 'T' && numberOf(f[FIELD_LINE], &number) && number > 0) {
            SldStep step;
            step.file = s.addFile(f[FIELD_FILE].ptr, f[FIELD_FILE].len);
            step.line = (int)number;
            step.at = (uint64_t)value;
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
        uint64_t       end = step->at + MOST_INSTRUCTION;
        if (i + 1 < steps.count && CORE_ARRAY_AT(&steps, SldStep, i + 1)->at < end) {
            end = CORE_ARRAY_AT(&steps, SldStep, i + 1)->at;
        }
        if (end == step->at) {
            continue;                                   /* the same address twice */
        }
        RdpAddress where;
        memset(&where, 0, sizeof(where));
        where.offset = step->at;
        s.addLine(step->file, step->line, where, end);
    }
    core_array_fini(&steps);
    return true;
}
