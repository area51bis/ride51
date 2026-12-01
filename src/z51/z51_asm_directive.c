/*
 * z51/z51_asm_directive.c - Directives and conditionals (see
 * z51_asm_internal.h). Directives are a table of names and handlers.
 */
#include "z51/z51_asm_internal.h"

#include "core/alloc.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#define MAX_VALUES 64

typedef void (*Handler)(Z51Asm *a, const char *rest, int mode);

/* ---- Data ------------------------------------------------------------------------------------ */

enum { DATA_PLAIN, DATA_ZERO_AFTER, DATA_LAST_HIGH };   /* DB, DZ, DC */

/* A string operand: more than one character, or between double quotes. */
static bool data_string(Z51Asm *a, const char *s, uint32_t *last)
{
    char q = *s;
    const char *p = s + 1, *e = p;
    if (q != '"' && q != '\'') {
        return false;
    }
    while (*e && *e != q) {
        if (*e == '\\' && q == '"' && e[1]) {
            e++;
        }
        e++;
    }
    if (*e != q || *z51_asm_skip_space(e + 1) || (e - p == 1 && q != '"')) {
        return false;
    }
    while (p < e) {
        *last = a->pc;
        z51_asm_emit(a, z51_asm_string_char(&p, q));
    }
    return true;
}

static void do_data(Z51Asm *a, const char *rest, int mode)
{
    char ops[MAX_VALUES][Z51_ASM_OPERAND_MAX];
    int n = z51_asm_split(rest, ops, MAX_VALUES), i;
    uint32_t last = 0;
    bool any = false;
    if (n > MAX_VALUES) {
        Z51_ASM_ERROR(a, "too many values on one line");
        n = MAX_VALUES;
    }
    if (n == 0) {
        Z51_ASM_ERROR(a, "a value is expected");
    }
    for (i = 0; i < n; i++) {
        const char *s = z51_asm_skip_space(ops[i]);
        int32_t v;
        bool unknown;
        uint32_t before = a->pc;
        if (data_string(a, s, &last)) {
            any = any || a->pc != before;
            continue;
        }
        z51_asm_eval(a, s, &v, &unknown);
        last = a->pc;
        any = true;
        z51_asm_emit_byte(a, v, unknown);
    }
    if (mode == DATA_ZERO_AFTER) {
        z51_asm_emit(a, 0);
    }
    if (mode == DATA_LAST_HIGH && any && a->final && last <= 0xFFFFu) {
        uint8_t *used;
        int bit;
        *z51_asm_cell(a, last, &used, &bit) |= 0x80;
    }
}

static void do_words(Z51Asm *a, const char *rest, int mode)
{
    char ops[MAX_VALUES][Z51_ASM_OPERAND_MAX];
    int n = z51_asm_split(rest, ops, MAX_VALUES), i;
    CORE_UNUSED(mode);
    if (n == 0 || n > MAX_VALUES) {
        Z51_ASM_ERROR(a, n ? "too many values on one line" : "a value is expected");
    }
    for (i = 0; i < n && i < MAX_VALUES; i++) {
        int32_t v;
        bool unknown;
        z51_asm_eval(a, ops[i], &v, &unknown);
        z51_asm_emit_word(a, v, unknown);
    }
}

static void do_space(Z51Asm *a, const char *rest, int mode)
{
    char ops[2][Z51_ASM_OPERAND_MAX];
    int n = z51_asm_split(rest, ops, 2);
    int32_t count, fill = 0, i;
    bool unknown = false;
    CORE_UNUSED(mode);
    if (n < 1 || n > 2) {
        Z51_ASM_ERROR(a, "DS: a size and optionally a value");
        return;
    }
    if (!z51_asm_known(a, ops[0], &count, "DS")) {
        return;
    }
    if (n == 2) {
        z51_asm_eval(a, ops[1], &fill, &unknown);
    }
    if (count < 0 || count > 65536) {
        Z51_ASM_ERROR(a, "DS %d: not a size", (int)count);
        return;
    }
    for (i = 0; i < count; i++) {
        z51_asm_emit_byte(a, fill, unknown);
    }
}

static void do_align(Z51Asm *a, const char *rest, int mode)
{
    char ops[2][Z51_ASM_OPERAND_MAX];
    int n = z51_asm_split(rest, ops, 2);
    int32_t alignment = 4, fill = 0;
    bool unknown = false;
    CORE_UNUSED(mode);
    if (n > 2 || (n >= 1 && !z51_asm_known(a, ops[0], &alignment, "ALIGN"))) {
        return;
    }
    if (n == 2) {
        z51_asm_eval(a, ops[1], &fill, &unknown);
    }
    if (alignment < 1 || alignment > 32768 || (alignment & (alignment - 1))) {
        Z51_ASM_ERROR(a, "ALIGN %d: a power of two", (int)alignment);
        return;
    }
    while (a->pc & (uint32_t)(alignment - 1)) {
        z51_asm_emit_byte(a, fill, unknown);
    }
}

static void do_org(Z51Asm *a, const char *rest, int mode)
{
    int32_t v;
    CORE_UNUSED(mode);
    if (z51_asm_known(a, rest, &v, "ORG")) {
        if (v < 0 || v > 0xFFFF) {
            Z51_ASM_ERROR(a, "ORG %d is outside memory", (int)v);
        }
        a->pc = (uint32_t)(v & 0xFFFF);
        a->line_pc = a->pc;
        a->pc_wrapped = false;
    }
}

/* ---- Files ----------------------------------------------------------------------------------- */

/* The text of a "quoted" (or <bracketed>) operand. */
static bool quoted(Z51Asm *a, const char *s, char *out, size_t size)
{
    char q;
    size_t n = 0;
    s = z51_asm_skip_space(s);
    q = *s;
    if (q != '"' && q != '\'' && q != '<') {
        Z51_ASM_ERROR(a, "a file name in quotes is expected");
        return false;
    }
    q = q == '<' ? '>' : q;
    s++;
    while (*s && *s != q && n + 1 < size) {
        out[n++] = *s++;
    }
    out[n] = '\0';
    if (*s != q) {
        Z51_ASM_ERROR(a, "the quotes are not closed");
        return false;
    }
    return true;
}

static void do_include(Z51Asm *a, const char *rest, int mode)
{
    char name[400], path[800];
    int f;
    CORE_UNUSED(mode);
    if (!quoted(a, rest, name, sizeof name)) {
        return;
    }
    z51_asm_resolve(a, name, path, sizeof path);
    f = z51_asm_load_file(a, path);
    if (f < 0) {
        Z51_ASM_ERROR(a, "cannot read %s", name);
        return;
    }
    if (a->depth >= Z51_ASM_MAX_INCLUDE) {
        Z51_ASM_ERROR(a, "INCLUDE nested too deep");
        return;
    }
    z51_asm_run_file(a, f);
    a->line_bytes = 0;                    /* the included lines have their own entries */
}

static void do_incbin(Z51Asm *a, const char *rest, int mode)
{
    char ops[3][Z51_ASM_OPERAND_MAX], name[400], path[800];
    int n = z51_asm_split(rest, ops, 3);
    size_t length;
    char *data;
    int32_t offset = 0, count, i;
    CORE_UNUSED(mode);
    if (n < 1 || n > 3 || !quoted(a, ops[0], name, sizeof name)) {
        return;
    }
    z51_asm_resolve(a, name, path, sizeof path);
    data = a->reader(a->reader_user, path, &length);
    if (!data) {
        Z51_ASM_ERROR(a, "cannot read %s", name);
        return;
    }
    count = (int32_t)length;
    if (n >= 2 && !z51_asm_known(a, ops[1], &offset, "INCBIN")) {
        offset = 0;
    }
    if (n >= 3 && !z51_asm_known(a, ops[2], &count, "INCBIN")) {
        count = 0;
    }
    if (n < 3) {
        count = (int32_t)length - offset;
    }
    if (offset < 0 || count < 0 || (size_t)offset + (size_t)count > length) {
        Z51_ASM_ERROR(a, "INCBIN: past the end of %s", name);
    } else {
        for (i = 0; i < count; i++) {
            z51_asm_emit(a, (uint8_t)data[offset + i]);
        }
    }
    core_free(data);
}

/* ---- Checks and the end ---------------------------------------------------------------------- */

static void do_assert(Z51Asm *a, const char *rest, int mode)
{
    int32_t v;
    bool unknown;
    CORE_UNUSED(mode);
    if (z51_asm_eval(a, rest, &v, &unknown) && !unknown && !v) {
        Z51_ASM_FINAL_ERROR(a, "ASSERT failed: %s", z51_asm_skip_space(rest));
    }
}

static void do_end(Z51Asm *a, const char *rest, int mode)
{
    CORE_UNUSED(rest);
    CORE_UNUSED(mode);
    a->ended = true;
}

/* ---- The Spectrum ---------------------------------------------------------------------------- */

static void do_device(Z51Asm *a, const char *rest, int mode)
{
    char ops[2][Z51_ASM_OPERAND_MAX];
    int n = z51_asm_split(rest, ops, 2);
    const char *s = z51_asm_skip_space(ops[0]);
    size_t len = strlen(s);
    int32_t ramtop = Z51_ASM_RAMTOP;
    int device;
    CORE_UNUSED(mode);
    while (len && isspace((unsigned char)s[len - 1])) {
        len--;
    }
    if (n == 1 && z51_asm_same_word(s, len, "none")) {
        a->device = 0;
        return;
    }
    device = z51_asm_same_word(s, len, "zxspectrum48")    ? 48 :
             z51_asm_same_word(s, len, "zxspectrum128")   ? 128 :
             z51_asm_same_word(s, len, "amstradcpc6128") ? Z51_ASM_CPC6128 : 0;
    if (!device || n > 2 || (device == Z51_ASM_CPC6128 && n > 1)) {
        Z51_ASM_ERROR(a, "DEVICE %s: only ZXSPECTRUM48 or ZXSPECTRUM128 [, ramtop], "
                         "AMSTRADCPC6128, or NONE",
                      z51_asm_skip_space(rest));
        return;
    }
    if (device == Z51_ASM_CPC6128) {   /* the CPC's 64K, nothing in it; pages at 4000h */
        a->device = device;
        a->bank = 1;
        if (a->final) {
            a->device6128 = true;
        }
        return;
    }
    if (n == 2 && !z51_asm_known(a, ops[1], &ramtop, "DEVICE's RAMTOP")) {
        return;
    }
    if (ramtop < 0x5D00 || ramtop > 0xFFFF) {
        Z51_ASM_ERROR(a, "DEVICE: RAMTOP %04Xh outside 5D00h..FFFFh", (unsigned)ramtop);
        return;
    }
    /* as in SjASMPlus: the memory is prepared once, with the last DEVICE's RAMTOP */
    a->ramtop_seen = (uint16_t)ramtop;
    a->device = device;
    a->bank = 0;
    if (device == 128 && a->final) {
        a->device128 = true;
    }
    if (a->final && !a->zx_ready) {
        z51_asm_zx_init_memory(a);
        a->zx_ready = true;
    }
}

enum { BANK_PAGE, BANK_SLOT };

/* PAGE n: bank n in the slot that changes: slot 3 (C000h) on the 128K, slot 1 (4000h) on the
 * 6128 (its own 1, or the extra 4-7). */
static void do_bank(Z51Asm *a, const char *rest, int mode)
{
    const char *what = mode == BANK_PAGE ? "PAGE" : "SLOT";
    bool cpc = a->device == Z51_ASM_CPC6128;
    int32_t v;
    if (a->device != 128 && !cpc) {
        Z51_ASM_ERROR(a, "%s needs DEVICE ZXSPECTRUM128 or AMSTRADCPC6128", what);
        return;
    }
    if (!z51_asm_known(a, rest, &v, what)) {
        return;
    }
    if (mode == BANK_PAGE && cpc && v != 1 && (v < 4 || v > 7)) {
        Z51_ASM_ERROR(a, "PAGE %d: at 4000h the 6128 has its bank 1 or the extra 4 to 7", (int)v);
    } else if (mode == BANK_PAGE && (v < 0 || v > 7)) {
        Z51_ASM_ERROR(a, "PAGE %d: the 128K has banks 0 to 7", (int)v);
    } else if (mode == BANK_PAGE) {
        a->bank = (int)v;
    } else if (v != (cpc ? 1 : 3)) {
        Z51_ASM_ERROR(a, "SLOT %d: only slot %d (%s) changes its bank", (int)v, cpc ? 1 : 3,
                      cpc ? "4000h" : "C000h");
    }
}

/* AROUND from, to, size (Z51's, D-087): `size` bytes from here would cross `from` (or here is
 * between `from` and `to`): they go on at `to` instead. `size` is that of the pass before (an
 * unknown one 0), so the code round a bank's window settles as the passes go on. */
static void do_around(Z51Asm *a, const char *rest, int mode)
{
    char ops[3][Z51_ASM_OPERAND_MAX];
    int32_t from, to, size = 0;
    bool unknown = false;
    CORE_UNUSED(mode);
    if (z51_asm_split(rest, ops, 3) != 3) {
        Z51_ASM_ERROR(a, "AROUND from, to, size");
        return;
    }
    if (!z51_asm_known(a, ops[0], &from, "AROUND") || !z51_asm_known(a, ops[1], &to, "AROUND")) {
        return;
    }
    if (!z51_asm_eval(a, ops[2], &size, &unknown) || unknown) {
        size = 0;
    }
    if (((int32_t)a->pc >= from && (int32_t)a->pc < to) ||
        ((int32_t)a->pc < from && (int32_t)a->pc + size > from)) {
        a->pc = (uint32_t)to;
        a->line_pc = a->pc;
    }
}

static void do_save(Z51Asm *a, const char *rest, int mode)
{
    bool sna = mode == Z51_ASM_OUTPUT_SNA;
    const char *what = sna ? "SAVESNA" : "SAVEBIN";
    char ops[3][Z51_ASM_OPERAND_MAX];
    int n = z51_asm_split(rest, ops, 3);
    int32_t v1 = 0, v2 = 0;
    Z51AsmOutputAt o;
    memset(&o, 0, sizeof o);
    o.out.kind = (Z51AsmOutputKind)mode;
    if ((sna && n != 2) || (!sna && n != 3)) {
        Z51_ASM_ERROR(a, sna ? "SAVESNA \"file\",start" : "SAVEBIN \"file\",address,length");
        return;
    }
    if (!quoted(a, ops[0], o.out.path, sizeof o.out.path)) {
        return;
    }
    if (!z51_asm_known(a, ops[1], &v1, what) || (!sna && !z51_asm_known(a, ops[2], &v2, what))) {
        return;
    }
    if (sna && a->device != 48 && a->device != 128) {
        Z51_ASM_ERROR(a, "SAVESNA needs DEVICE ZXSPECTRUM48 or ZXSPECTRUM128");
        return;
    }
    if (v1 < 0 || v1 > 0xFFFF || v2 < 0 || v1 + v2 > 0x10000) {
        Z51_ASM_ERROR(a, "%s: outside memory", what);
        return;
    }
    o.out.start = (uint16_t)v1;
    o.out.length = (uint16_t)v2;
    o.out.device = a->device;
    o.out.bank = a->bank;
    o.file = a->file;
    o.line = a->line;
    if (a->final) {
        core_array_append(&a->outputs, &o);
    }
}

/* ---- The table ------------------------------------------------------------------------------- */

static const struct {
    const char *name;
    Handler     handler;
    int         mode;
} DIRECTIVES[] = {
    { "org", do_org, 0 },
    { "db", do_data, DATA_PLAIN },        { "defb", do_data, DATA_PLAIN },
    { "byte", do_data, DATA_PLAIN },      { "dm", do_data, DATA_PLAIN },
    { "defm", do_data, DATA_PLAIN },      { "dz", do_data, DATA_ZERO_AFTER },
    { "dc", do_data, DATA_LAST_HIGH },
    { "dw", do_words, 0 },                { "defw", do_words, 0 },
    { "word", do_words, 0 },
    { "ds", do_space, 0 },                { "defs", do_space, 0 },
    { "block", do_space, 0 },
    { "align", do_align, 0 },
    { "include", do_include, 0 },         { "incbin", do_incbin, 0 },
    { "assert", do_assert, 0 },
    { "device", do_device, 0 },
    { "page", do_bank, BANK_PAGE },       { "slot", do_bank, BANK_SLOT },
    { "around", do_around, 0 },
    { "savesna", do_save, Z51_ASM_OUTPUT_SNA },
    { "savebin", do_save, Z51_ASM_OUTPUT_BIN },
    { "end", do_end, 0 }
};

bool z51_asm_directive(Z51Asm *a, const char *word, const char *rest)
{
    size_t i, n = strlen(word);
    for (i = 0; i < CORE_ARRAY_COUNT(DIRECTIVES); i++) {
        if (z51_asm_same_word(word, n, DIRECTIVES[i].name)) {
            DIRECTIVES[i].handler(a, rest, DIRECTIVES[i].mode);
            return true;
        }
    }
    return false;
}

/* ---- Conditionals ---------------------------------------------------------------------------- */

bool z51_asm_active(const Z51Asm *a)
{
    return a->nif == 0 || a->ifs[a->nif - 1].active;
}

/* IFDEF / IFNDEF's name defined in this pass. */
static bool defined_name(Z51Asm *a, const char *rest, bool *out)
{
    const char *s = z51_asm_skip_space(rest);
    char name[Z51_ASM_NAME_MAX];
    const Z51AsmSymbol *sym;
    size_t n = 0;
    while (z51_asm_ident_char(s[n])) {
        n++;
    }
    if (n == 0 || *z51_asm_skip_space(s + n)) {
        Z51_ASM_ERROR(a, "a name is expected");
        return false;
    }
    if (!z51_asm_full_name(a, s, n, name)) {
        return false;
    }
    sym = z51_asm_find_symbol(a, name);
    *out = sym && (sym->external || sym->pass == a->pass);
    return true;
}

static void open_if(Z51Asm *a, const char *word, const char *rest)
{
    bool parent = z51_asm_active(a), cond = false;
    size_t n = strlen(word);
    Z51AsmIf *f;
    if (a->nif == Z51_ASM_MAX_IF) {
        Z51_ASM_ERROR(a, "IF nested too deep");
        return;
    }
    if (parent && z51_asm_same_word(word, n, "if")) {
        int32_t v;
        cond = z51_asm_known(a, rest, &v, "IF") && v != 0;
    } else if (parent && defined_name(a, rest, &cond) && z51_asm_same_word(word, n, "ifndef")) {
        cond = !cond;
    }
    f = &a->ifs[a->nif++];
    f->parent = parent;
    f->active = parent && cond;
    f->taken = parent && cond;
    f->in_else = false;
}

bool z51_asm_conditional(Z51Asm *a, const char *word, const char *rest)
{
    size_t n = strlen(word);
    if (z51_asm_same_word(word, n, "if") || z51_asm_same_word(word, n, "ifdef") ||
        z51_asm_same_word(word, n, "ifndef")) {
        open_if(a, word, rest);
        return true;
    }
    if (z51_asm_same_word(word, n, "else")) {
        Z51AsmIf *f = a->nif ? &a->ifs[a->nif - 1] : NULL;
        if (!f || f->in_else) {
            Z51_ASM_ERROR(a, "ELSE without IF");
            return true;
        }
        f->in_else = true;
        f->active = f->parent && !f->taken;
        f->taken = true;
        return true;
    }
    if (z51_asm_same_word(word, n, "endif")) {
        if (!a->nif) {
            Z51_ASM_ERROR(a, "ENDIF without IF");
        } else {
            a->nif--;
        }
        return true;
    }
    return false;
}
