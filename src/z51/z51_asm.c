/*
 * z51/z51_asm.c - The assembler's passes, lines, labels, symbols and
 * messages, and its API (see z51_asm.h).
 */
#include "z51/z51_asm_internal.h"

#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---- Text ------------------------------------------------------------------------------------ */

const char *z51_asm_skip_space(const char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r') {
        s++;
    }
    return s;
}

size_t z51_asm_trim(const char *s, size_t n, const char **out)
{
    while (n && isspace((unsigned char)*s)) {
        s++, n--;
    }
    while (n && isspace((unsigned char)s[n - 1])) {
        n--;
    }
    *out = s;
    return n;
}

bool z51_asm_ident_start(int c)
{
    return isalpha((unsigned char)c) || c == '_' || c == '.' || c == '@';
}

bool z51_asm_ident_char(int c)
{
    return isalnum((unsigned char)c) || c == '_' || c == '.' || c == '@' || c == '?';
}

bool z51_asm_same_word(const char *s, size_t n, const char *word)
{
    size_t i;
    for (i = 0; i < n; i++) {
        if (tolower((unsigned char)s[i]) != word[i]) {
            return false;
        }
    }
    return word[n] == '\0';
}

/* ---- Messages -------------------------------------------------------------------------------- */

void z51_asm_message(Z51Asm *a, bool warning, const char *fmt, ...)
{
    Z51AsmMessage *m;
    const Z51AsmFile *file = NULL;
    va_list args;
    if (!warning && ++a->errors > Z51_ASM_MAX_ERRORS) {
        return;
    }
    if (a->file >= 0 && (size_t)a->file < a->files.count) {
        file = CORE_ARRAY_AT(&a->files, Z51AsmFile, (size_t)a->file);
    }
    m = (Z51AsmMessage *)core_array_push(&a->messages);
    m->file = file ? file->path : "";
    m->line = a->line;
    m->warning = warning;
    va_start(args, fmt);
    vsnprintf(m->text, sizeof m->text, fmt, args);
    va_end(args);
}

/* ---- Symbols --------------------------------------------------------------------------------- */

static uint32_t hash_name(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s) {
        h = (h ^ (uint8_t)*s++) * 16777619u;
    }
    return h;
}

static void hash_insert(Z51Asm *a, size_t index)
{
    const Z51AsmSymbol *s = CORE_ARRAY_AT(&a->symbols, Z51AsmSymbol, index);
    size_t h = hash_name(s->name) & (a->hash_size - 1);
    while (a->hash[h]) {
        h = (h + 1) & (a->hash_size - 1);
    }
    a->hash[h] = (uint32_t)index + 1;
}

static void rehash(Z51Asm *a)
{
    size_t i;
    core_free(a->hash);
    a->hash_size = a->hash_size ? a->hash_size * 2 : 256;
    a->hash = (uint32_t *)core_alloc_zero(a->hash_size * sizeof *a->hash);
    for (i = 0; i < a->symbols.count; i++) {
        hash_insert(a, i);
    }
}

Z51AsmSymbol *z51_asm_find_symbol(const Z51Asm *a, const char *name)
{
    size_t h = hash_name(name) & (a->hash_size - 1);
    while (a->hash[h]) {
        Z51AsmSymbol *s = CORE_ARRAY_AT(&a->symbols, Z51AsmSymbol, a->hash[h] - 1);
        if (strcmp(s->name, name) == 0) {
            return s;
        }
        h = (h + 1) & (a->hash_size - 1);
    }
    return NULL;
}

static Z51AsmSymbol *add_symbol(Z51Asm *a, const char *name)
{
    Z51AsmSymbol *s;
    if ((a->symbols.count + 1) * 2 > a->hash_size) {
        rehash(a);
    }
    s = (Z51AsmSymbol *)core_array_push(&a->symbols);
    memset(s, 0, sizeof *s);
    s->name = core_str_dup(name);
    s->pass = -1;
    hash_insert(a, a->symbols.count - 1);
    return s;
}

bool z51_asm_symbol_known(const Z51Asm *a, const Z51AsmSymbol *s)
{
    return s->external || s->pass == a->pass || (s->pass >= 0 && !s->redefinable);
}

/* A label's full name: .local under the last global one. */
bool z51_asm_full_name(Z51Asm *a, const char *s, size_t n, char *out)
{
    if (n && s[0] == '.') {
        if (!a->global[0]) {
            Z51_ASM_ERROR(a, "local label '%.*s' before any global one", (int)n, s);
            return false;
        }
        if (strlen(a->global) + n >= Z51_ASM_NAME_MAX) {
            Z51_ASM_ERROR(a, "name too long");
            return false;
        }
        {
            size_t g = strlen(a->global);
            memcpy(out, a->global, g);
            memcpy(out + g, s, n);
            out[g + n] = '\0';
        }
        return true;
    }
    if (n >= Z51_ASM_NAME_MAX) {
        Z51_ASM_ERROR(a, "name too long");
        return false;
    }
    memcpy(out, s, n);
    out[n] = '\0';
    return true;
}

static void define(Z51Asm *a, const char *name, int32_t value, bool redefinable)
{
    Z51AsmSymbol *s = z51_asm_find_symbol(a, name);
    if (!s) {
        s = add_symbol(a, name);
    } else if (s->external) {
        Z51_ASM_ERROR(a, "'%s' is already defined outside", name);
        return;
    } else if (s->pass == a->pass && !(redefinable && s->redefinable)) {
        Z51_ASM_ERROR(a, "'%s' is defined twice", name);
        return;
    } else if (s->pass >= 0 && s->redefinable != redefinable) {
        Z51_ASM_ERROR(a, "'%s' is defined with EQU and with =", name);
        return;
    }
    if (!redefinable && s->pass >= 0 && s->value != value) {
        a->changed = true;
    }
    s->value = value;
    s->pass = a->pass;
    s->redefinable = redefinable;
}

/* ---- Files ----------------------------------------------------------------------------------- */

static int add_file(Z51Asm *a, const char *path, char *text, size_t length)
{
    Z51AsmFile *f = (Z51AsmFile *)core_array_push(&a->files);
    f->path = core_str_dup(path);
    f->text = text;
    f->length = length;
    return (int)a->files.count - 1;
}

int z51_asm_load_file(Z51Asm *a, const char *path)
{
    size_t i, length;
    char *text;
    for (i = 0; i < a->files.count; i++) {
        if (strcmp(CORE_ARRAY_AT(&a->files, Z51AsmFile, i)->path, path) == 0) {
            return (int)i;
        }
    }
    text = a->reader(a->reader_user, path, &length);
    return text ? add_file(a, path, text, length) : -1;
}

/* A path relative to the file being assembled when it is there, else as
 * given (relative to where the assembler runs). */
void z51_asm_resolve(Z51Asm *a, const char *name, char *out, size_t size)
{
    CoreStrBuf path;
    CoreStr given = core_str_from_cstr(name);
    const Z51AsmFile *current;
    snprintf(out, size, "%s", name);
    if (a->file < 0 || core_path_is_absolute(given)) {
        return;
    }
    core_strbuf_init(&path);
    current = CORE_ARRAY_AT(&a->files, Z51AsmFile, (size_t)a->file);
    core_strbuf_append_str(&path, core_path_parent(core_str_from_cstr(current->path)));
    if (path.len) {
        size_t length;
        char *probe;
        core_path_append(&path, given);
        probe = a->reader(a->reader_user, core_strbuf_cstr(&path), &length);
        if (probe) {
            core_free(probe);
            snprintf(out, size, "%s", core_strbuf_cstr(&path));
        }
    }
    core_strbuf_fini(&path);
}

/* ---- Lines ----------------------------------------------------------------------------------- */

/* Cuts a comment (; or //) outside quotes; af' is not a quote. */
static void cut_comment(char *s)
{
    char *p;
    for (p = s; *p; p++) {
        if (*p == '\'' && p - s >= 2 && tolower((unsigned char)p[-1]) == 'f' &&
            tolower((unsigned char)p[-2]) == 'a') {
            continue;
        }
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            while (*p && *p != q) {
                if (*p == '\\' && q == '"' && p[1]) {
                    p++;
                }
                p++;
            }
            if (!*p) {
                return;
            }
            continue;
        }
        if (*p == ';' || (p[0] == '/' && p[1] == '/')) {
            *p = '\0';
            return;
        }
    }
}

/* A label: at the start of the line, or any name followed by a colon. */
static const char *read_label(const char *p, const char **label, size_t *length)
{
    const char *q;
    *label = NULL;
    *length = 0;
    if (z51_asm_ident_start(*p)) {
        q = p;
        while (z51_asm_ident_char(*q)) {
            q++;
        }
        *label = p;
        *length = (size_t)(q - p);
        return *q == ':' ? q + 1 : q;
    }
    q = z51_asm_skip_space(p);
    if (z51_asm_ident_start(*q)) {
        const char *t = q;
        while (z51_asm_ident_char(*q)) {
            q++;
        }
        if (*q == ':' && q[1] != ':') {
            *label = t;
            *length = (size_t)(q - t);
            return q + 1;
        }
    }
    return p;
}

/* Each CPU's instructions (Z51AsmCpu's order). */
static bool (*const INSTRUCTIONS[])(Z51Asm *, const char *, const char *) = {
    z51_asm_instruction, z51_asm_instruction_6502, z51_asm_instruction_65816,
    z51_asm_instruction_spc700, z51_asm_instruction_sm83
};

/* A label on its line: EQU / = / DEFL give it a value, else the address. */
static bool define_label(Z51Asm *a, const char *label, size_t length, const char *word,
                         const char *rest)
{
    char name[Z51_ASM_NAME_MAX];
    size_t n = strlen(word);
    bool is_equ = z51_asm_same_word(word, n, "equ");
    bool is_set = strcmp(word, "=") == 0 || z51_asm_same_word(word, n, "defl");
    if (!z51_asm_full_name(a, label, length, name)) {
        return true;
    }
    if (is_equ || is_set) {
        int32_t v;
        bool unknown;
        if (z51_asm_eval(a, rest, &v, &unknown) && (!unknown || !is_set)) {
            define(a, name, v, is_set);
        }
        return true;
    }
    if (label[0] != '.') {
        snprintf(a->global, sizeof a->global, "%s", name);
    }
    define(a, name, (int32_t)a->pc + a->disp, false);
    return false;
}

static void assemble_line(Z51Asm *a, char *s)
{
    const char *p, *label, *rest;
    size_t label_length, wn = 0;
    char word[32];
    cut_comment(s);
    a->line_pc = (uint32_t)((int32_t)a->pc + a->disp);
    a->line_bytes = 0;
    a->line_widths = (uint8_t)a->widths;
    p = z51_asm_skip_space(read_label(s, &label, &label_length));
    if (*p == '=') {
        wn = 1;
    } else {
        while ((isalnum((unsigned char)p[wn]) || p[wn] == '_') && wn < sizeof word - 1) {
            wn++;
        }
    }
    memcpy(word, p, wn);
    word[wn] = '\0';
    rest = p + wn;
    if (z51_asm_conditional(a, word, rest)) {             /* also while skipping */
        if (label && z51_asm_active(a)) {
            Z51_ASM_ERROR(a, "a label before %s", word);
        }
        return;
    }
    if (!z51_asm_active(a)) {
        return;
    }
    if (label && define_label(a, label, label_length, word, rest)) {
        return;
    }
    if (wn == 0) {
        if (*p) {
            Z51_ASM_ERROR(a, "cannot understand: %s", p);
        }
        return;
    }
    if (strcmp(word, "=") == 0 || z51_asm_same_word(word, wn, "equ") ||
        z51_asm_same_word(word, wn, "defl")) {
        Z51_ASM_ERROR(a, "%s without a name", word);
        return;
    }
    if (!z51_asm_directive(a, word, rest) && !INSTRUCTIONS[a->cpu](a, word, rest)) {
        Z51_ASM_ERROR(a, "unknown instruction: %s", word);
    }
}

static void record_line(Z51Asm *a, int file, int line)
{
    Z51AsmLine *l = (Z51AsmLine *)core_array_push(&a->lines);
    l->file = file;
    l->line = line;
    l->address = (uint16_t)(a->line_pc - (uint32_t)a->disp);   /* (where it goes) */
    l->length = (uint16_t)a->line_bytes;
    l->bank = z51_asm_line_bank(a, a->line_pc - (uint32_t)a->disp);
    l->widths = a->line_widths;
}

void z51_asm_run_file(Z51Asm *a, int f)
{
    int saved_file = a->file, saved_line = a->line, nif = a->nif, number = 0;
    const Z51AsmFile *file = CORE_ARRAY_AT(&a->files, Z51AsmFile, (size_t)f);
    CoreStrBuf buffer;
    size_t pos = 0;
    core_strbuf_init(&buffer);
    a->depth++;
    a->file = f;
    while (pos < file->length && !a->ended) {
        size_t end = pos, i;
        while (end < file->length && file->text[end] != '\n') {
            end++;
        }
        core_strbuf_clear(&buffer);
        core_strbuf_append(&buffer, "", 0);                 /* data is never NULL */
        for (i = pos; i < end; i++) {
            core_strbuf_append_char(&buffer, file->text[i] ? file->text[i] : ' ');
        }
        a->line = ++number;
        assemble_line(a, buffer.data);
        if (a->final && a->line_bytes) {
            record_line(a, f, number);
        }
        file = CORE_ARRAY_AT(&a->files, Z51AsmFile, (size_t)f);   /* INCLUDE may move the list */
        pos = end + 1;
    }
    core_strbuf_fini(&buffer);
    if (a->nif > nif && !a->ended) {
        Z51_ASM_ERROR(a, "IF without ENDIF");
        a->nif = nif;
    }
    a->depth--;
    a->file = saved_file;
    a->line = saved_line;
}

/* ---- The passes ------------------------------------------------------------------------------ */

static void start_pass(Z51Asm *a)
{
    a->pc = 0;
    a->pc_wrapped = false;
    a->displaced = false;
    a->disp = 0;
    a->global[0] = '\0';
    a->ended = false;
    a->device = 0;
    a->cpu = a->cpu_start;
    a->widths = W65816ISA_M8 | W65816ISA_X8;
    a->bank = 0;
    a->nif = 0;
    a->depth = 0;
    a->file = -1;
    a->line = 0;
}

static void clear_results(Z51Asm *a)
{
    memset(a->memory, 0, sizeof a->memory);
    memset(a->used, 0, sizeof a->used);
    for (int b = 0; b < Z51_BANK_COUNT; b++) {
        if (a->banks[b]) {
            memset(a->banks[b], 0, Z51_ASM_BANK_MAX + Z51_ASM_BANK_MAX / 8u);
        }
    }
    a->banked = NULL;
    core_array_clear(&a->messages);
    a->errors = 0;
    core_array_clear(&a->lines);
    core_array_clear(&a->outputs);
}

/* SAVESNA's warning: the BASIC stack under RAMTOP was overwritten. */
static void check_outputs(Z51Asm *a)
{
    size_t i;
    for (i = 0; i < a->outputs.count; i++) {
        const Z51AsmOutputAt *o = CORE_ARRAY_AT(&a->outputs, Z51AsmOutputAt, i);
        uint16_t sp;
        if (o->out.kind == Z51_ASM_OUTPUT_SNA && o->out.device == 48 &&
            !z51_asm_zx_stack_intact(a, &sp)) {
            a->file = o->file;
            a->line = o->line;
            z51_asm_message(a, true, "SAVESNA: the BASIC stack under RAMTOP was overwritten; "
                                     "the start address goes to 4000h");
        }
    }
    a->file = -1;
    a->line = 0;
}

static bool run(Z51Asm *a, int main_file)
{
    int pass;
    a->assembled = true;
    for (pass = 1;; pass++) {
        bool last = pass >= Z51_ASM_MAX_PASSES;
        a->pass = pass;
        a->final = false;
        a->changed = false;
        core_array_clear(&a->messages);
        a->errors = 0;
        a->ramtop_seen = 0;
        a->zx_ready = false;
        start_pass(a);
        z51_asm_run_file(a, main_file);
        if (a->displaced) {
            Z51_ASM_ERROR(a, "DISP without ENT");
        }
        if (a->errors) {
            break;                        /* errors that do not depend on values */
        }
        if ((pass >= 2 && !a->changed) || last) {
            /* the last pass: nothing moved in the one before */
            a->pass = pass + 1;
            clear_results(a);
            a->ramtop = a->ramtop_seen;
            a->final = true;
            start_pass(a);
            z51_asm_run_file(a, main_file);
            /* the 64K view: the window as the machine starts (the 128K's bank 0 at C000h) */
            if (a->banked && a->banks[a->banked->start]) {
                const uint8_t *bank = a->banks[a->banked->start];
                memcpy(a->memory + a->banked->window, bank, a->banked->size);
                memcpy(a->used + a->banked->window / 8u, bank + Z51_ASM_BANK_MAX,
                       a->banked->size / 8u);
            }
            break;
        }
    }
    a->file = -1;
    a->line = 0;
    if (!a->errors) {
        check_outputs(a);
    }
    return a->errors == 0;
}

/* ---- API ------------------------------------------------------------------------------------- */

Z51Asm *z51_asm_create(Z51AsmReader reader, void *user)
{
    Z51Asm *a = (Z51Asm *)core_alloc_zero(sizeof *a);
    a->reader = reader;
    a->reader_user = user;
    core_array_init(&a->files, sizeof(Z51AsmFile));
    core_array_init(&a->symbols, sizeof(Z51AsmSymbol));
    core_array_init(&a->messages, sizeof(Z51AsmMessage));
    core_array_init(&a->lines, sizeof(Z51AsmLine));
    core_array_init(&a->outputs, sizeof(Z51AsmOutputAt));
    a->encoder = z80isa_encoder_create();
    a->encoder_6502 = m6502isa_encoder_create();
    a->encoder_sm83 = sm83isa_encoder_create();
    a->file = -1;
    rehash(a);
    return a;
}

void z51_asm_destroy(Z51Asm *a)
{
    size_t i;
    if (!a) {
        return;
    }
    for (i = 0; i < a->files.count; i++) {
        Z51AsmFile *f = CORE_ARRAY_AT(&a->files, Z51AsmFile, i);
        core_free(f->path);
        core_free(f->text);
    }
    for (i = 0; i < a->symbols.count; i++) {
        core_free(CORE_ARRAY_AT(&a->symbols, Z51AsmSymbol, i)->name);
    }
    core_array_fini(&a->files);
    core_array_fini(&a->symbols);
    core_array_fini(&a->messages);
    core_array_fini(&a->lines);
    core_array_fini(&a->outputs);
    core_free(a->hash);
    for (i = 0; i < Z51_BANK_COUNT; i++) {
        core_free(a->banks[i]);
    }
    z80isa_encoder_destroy(a->encoder);
    m6502isa_encoder_destroy(a->encoder_6502);
    sm83isa_encoder_destroy(a->encoder_sm83);
    core_free(a);
}

void z51_asm_set_cpu(Z51Asm *a, Z51AsmCpu cpu)
{
    a->cpu_start = cpu;
}

void z51_asm_define(Z51Asm *a, const char *name, int32_t value)
{
    Z51AsmSymbol *s = z51_asm_find_symbol(a, name);
    if (!s) {
        s = add_symbol(a, name);
    }
    s->value = value;
    s->external = true;
}

bool z51_asm_assemble_file(Z51Asm *a, const char *path)
{
    int f;
    CORE_ASSERT(!a->assembled);
    f = z51_asm_load_file(a, path);
    if (f < 0) {
        a->file = -1;
        a->line = 0;
        Z51_ASM_ERROR(a, "cannot read %s", path);
        return false;
    }
    return run(a, f);
}

bool z51_asm_assemble_text(Z51Asm *a, const char *name, const char *text)
{
    CORE_ASSERT(!a->assembled);
    return run(a, add_file(a, name, core_str_dup(text), strlen(text)));
}

size_t z51_asm_error_count(const Z51Asm *a)
{
    return a->errors;
}

size_t z51_asm_message_count(const Z51Asm *a)
{
    return a->messages.count;
}

const Z51AsmMessage *z51_asm_message_at(const Z51Asm *a, size_t i)
{
    return i < a->messages.count ? CORE_ARRAY_AT(&a->messages, Z51AsmMessage, i) : NULL;
}

const uint8_t *z51_asm_memory(const Z51Asm *a)
{
    return a->memory;
}

bool z51_asm_used(const Z51Asm *a, uint16_t address)
{
    return (a->used[address >> 3] >> (address & 7)) & 1;
}

bool z51_asm_range(const Z51Asm *a, uint16_t *low, uint16_t *high)
{
    long lo = -1, hi = -1, i;
    for (i = 0; i < 65536; i++) {
        if (z51_asm_used(a, (uint16_t)i)) {
            lo = lo < 0 ? i : lo;
            hi = i;
        }
    }
    if (lo < 0) {
        return false;
    }
    *low = (uint16_t)lo;
    *high = (uint16_t)hi;
    return true;
}

bool z51_asm_symbol(const Z51Asm *a, const char *name, int32_t *value)
{
    const Z51AsmSymbol *s = z51_asm_find_symbol(a, name);
    if (!s || (s->pass == -1 && !s->external)) {
        return false;
    }
    *value = s->value;
    return true;
}

size_t z51_asm_symbol_count(const Z51Asm *a)
{
    return a->symbols.count;
}

const char *z51_asm_symbol_at(const Z51Asm *a, size_t i, int32_t *value)
{
    const Z51AsmSymbol *s;
    if (i >= a->symbols.count) {
        return NULL;
    }
    s = CORE_ARRAY_AT(&a->symbols, Z51AsmSymbol, i);
    *value = s->value;
    return s->name;
}

size_t z51_asm_file_count(const Z51Asm *a)
{
    return a->files.count;
}

const char *z51_asm_file_name(const Z51Asm *a, size_t i)
{
    return i < a->files.count ? CORE_ARRAY_AT(&a->files, Z51AsmFile, i)->path : NULL;
}

size_t z51_asm_line_count(const Z51Asm *a)
{
    return a->lines.count;
}

const Z51AsmLine *z51_asm_line_at(const Z51Asm *a, size_t i)
{
    return i < a->lines.count ? CORE_ARRAY_AT(&a->lines, Z51AsmLine, i) : NULL;
}

int z51_asm_device(const Z51Asm *a)
{
    return a->banked && a->banked->id == 128 ? 128 : a->zx_ready ? 48 : 0;
}

static const uint8_t ZEROS[Z51_ASM_BANK_MAX] = { 0 };   /* a bank never written */

const uint8_t *z51_asm_bank(const Z51Asm *a, int bank)
{
    int32_t same;
    if (!a->banked || bank < 0 || bank >= Z51_BANK_COUNT || !z51_asm_page_ok(a->banked, bank)) {
        return NULL;
    }
    same = z51_asm_same(a->banked, bank);
    return same >= 0 ? a->memory + same : a->banks[bank] ? a->banks[bank] : ZEROS;
}

bool z51_asm_bank_used(const Z51Asm *a, int bank, uint16_t offset)
{
    int32_t same;
    if (!z51_asm_bank(a, bank) || offset >= a->banked->size) {
        return false;
    }
    same = z51_asm_same(a->banked, bank);
    if (same >= 0) {
        return z51_asm_used(a, (uint16_t)(same + offset));
    }
    return a->banks[bank] &&
           (a->banks[bank][Z51_ASM_BANK_MAX + (offset >> 3)] >> (offset & 7)) & 1;
}

size_t z51_asm_output_count(const Z51Asm *a)
{
    return a->outputs.count;
}

const Z51AsmOutput *z51_asm_output_at(const Z51Asm *a, size_t i)
{
    return i < a->outputs.count ? &CORE_ARRAY_AT(&a->outputs, Z51AsmOutputAt, i)->out : NULL;
}
