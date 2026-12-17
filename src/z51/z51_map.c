/*
 * z51/z51_map.c - The map and the memory summary.
 */
#include "z51/z51_internal.h"

#include "core/str.h"

#include "core/alloc.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- the map */

static int32_t map_addr(const Z51 *r, const char *label)
{
    int32_t v;
    return z51_asm_symbol(r->as, label, &v) ? v : -1;
}

/* The instructions that call or jump to a label, each CPU's (Z51Cpu's order) */
static const char *const TRANSFERS[][7] = {
    { "\tcall ", "\tjp ", "\tjr ", "\tdjnz ", NULL },
    { "\tjsr ", "\tjmp ", NULL },
    { "\tjsr ", "\tjsl ", "\tjmp ", "\tjml ", "\tbra ", "\tbrl ", NULL },
    { "\tcall ", "\tjp ", "\tjr ", NULL },
};
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(TRANSFERS) == Z51_CPU_COUNT, transfers_by_cpu);

/* a line's call or jump: where its target starts (a condition before it still there); NULL */
static const char *transfer_target(const Z51 *r, const char *line)
{
    for (const char *const *m = TRANSFERS[r->profile->cpu]; *m; m++) {
        size_t n = strlen(*m);
        if (!strncmp(line, *m, n)) {
            return line + n;
        }
    }
    return NULL;
}

/* what a function's code calls or jumps to outside itself: other functions, the runtime routines,
 * the calls into banks (read from the assembly between its label and its @end) */
static void map_calls(const Z51 *r, const Z51Fn *f, CoreStrBuf *b)
{
    char start[300], end[300];
    snprintf(start, sizeof start, "%s:", f->s->label);
    snprintf(end, sizeof end, "%s.@end:", f->s->label);
    size_t ls = strlen(start), le = strlen(end);
    const char *p = r->out;
    bool in = false;
    char seen[2048] = " ";
    while (p && *p) {
        const char *eol = strchr(p, '\n');
        size_t n = eol ? (size_t)(eol - p) : strlen(p);
        if (!in && n >= ls && !strncmp(p, start, ls) &&
            (n == ls || p[ls] == '\t' || p[ls] == ' ')) {
            in = true;
        } else if (in && n >= le && !strncmp(p, end, le)) {
            break;
        } else if (in) {
            const char *t = transfer_target(r, p);
            if (t) {
                const char *comma = memchr(t, ',', n - (size_t)(t - p));
                if (comma) {
                    t = comma + 1;
                }
                size_t k = n - (size_t)(t - p);
                char name[300];
                snprintf(name, sizeof name, "%.*s", (int)(k < 299 ? k : 299), t);
                bool own = !strncmp(name, f->s->label, strlen(f->s->label)) &&
                           name[strlen(f->s->label)] == '.';
                char key[304];
                snprintf(key, sizeof key, " %s ", name);
                if (!own && name[0] != '(' && !strstr(seen, key) &&
                    strlen(seen) + strlen(name) + 2 < sizeof seen) {
                    strcat(seen, name), strcat(seen, " ");
                    core_strbuf_append_fmt(b, " %s", name);
                }
            }
        }
        p = eol ? eol + 1 : NULL;
    }
}

static const char *map_file(const Z51 *r, int unit)
{
    if (unit < 0 || unit >= r->nunits) {
        return "";
    }
    return z51_file_name(r, r->units[unit].file);
}

char *z51_make_map(const Z51 *r)
{
    if (!r->as) {
        return NULL;
    }
    CoreStrBuf b;
    core_strbuf_init(&b);
    core_strbuf_append_fmt(&b,
                           "; Z51 map: name = $address ; kind, bytes, bank, file, locals, calls\n");
    for (int i = 0; i < r->nfns; i++) {
        const Z51Fn *f = r->fns[i];
        if (!f->reach || f->external) {
            continue;
        }
        int32_t lo = map_addr(r, f->s->label),
                hi = map_addr(r, z51_strf((Z51 *)r, "%s.@end", f->s->label));
        if (lo < 0) {
            continue;
        }
        char bank[8];
        snprintf(bank, sizeof bank, z51_fn_bank(f) < 0 ? "-" : "%d", z51_fn_bank(f));
        core_strbuf_append_fmt(&b, "%s = $%04X ; fn, %d, %s, %s, %d,", f->s->label, (unsigned)lo,
                               hi >= lo ? (int)(hi - lo) : 0, bank, map_file(r, f->unit), f->frame);
        map_calls(r, f, &b);
        core_strbuf_append_fmt(&b, "\n");
    }
    static const char *const RT[] = { "@mul8",   "@div8",    "@mul16",  "@div16",
                                      "@div8s",  "@div16s",  "@mulfix", "@mulsfix",
                                      "@divfix", "@divsfix", "@farret" };
    for (size_t i = 0; i < sizeof RT / sizeof *RT; i++) {
        int32_t lo = map_addr(r, RT[i]), hi = map_addr(r, z51_strf((Z51 *)r, "%s.@end", RT[i]));
        if (lo < 0 || hi < lo) {
            continue;
        }
        core_strbuf_append_fmt(&b, "%s = $%04X ; rt, %d, -, , 0,", RT[i], (unsigned)lo,
                               (int)(hi - lo));
        if (!strcmp(RT[i], "@div8s")) {
            core_strbuf_append_fmt(&b, " @div8");
        }
        if (!strcmp(RT[i], "@div16s")) {
            core_strbuf_append_fmt(&b, " @div16");
        }
        if (!strcmp(RT[i], "@mulsfix")) {
            core_strbuf_append_fmt(&b, " @mulfix");
        }
        if (!strcmp(RT[i], "@divsfix")) {
            core_strbuf_append_fmt(&b, " @divfix");
        }
        core_strbuf_append_fmt(&b, "\n");
    }
    for (int i = 0; i < r->nfns; i++) { /* the calls into banks */
        const Z51Fn *f = r->fns[i];
        if (!f->reach || !f->far) {
            continue;
        }
        const char *l = z51_strf((Z51 *)r, "@far.%s", f->s->label);
        int32_t lo = map_addr(r, l), hi = map_addr(r, z51_strf((Z51 *)r, "%s.@end", l));
        if (lo >= 0 && hi >= lo) {
            core_strbuf_append_fmt(&b, "%s = $%04X ; rt, %d, -, , 0, %s @farret\n", l, (unsigned)lo,
                                   (int)(hi - lo), f->s->label);
        }
    }
    for (int i = 0; i < r->nsyms + r->ndatas; i++) { /* variables and constant data */
        const Z51Sym *s = i < r->nsyms ? r->syms[i] : r->datas[i - r->nsyms];
        bool var = s->kind == Z51_S_VAR, data = i >= r->nsyms;
        if (!s->needed && !data) {
            continue;
        }
        if (!var && !(s->kind == Z51_S_CONST && s->readonly)) {
            continue;
        }
        if (!s->label) {
            continue;
        }
        int32_t a = s->at ? s->addr : map_addr(r, s->label);
        if (a < 0) {
            continue;
        }
        int bk = z51_sym_bank(s);
        char bank[8];
        snprintf(bank, sizeof bank, bk < 0 ? "-" : "%d", bk);
        core_strbuf_append_fmt(&b, "%s = $%04X ; %s, %d, %s, %s, 0,\n", s->label, (unsigned)a,
                               data                  ? "data"
                               : s->at               ? "at"
                               : var && !s->readonly ? "var"
                                                     : "const",
                               z51_size_of(r, s->type), bank, map_file(r, s->unit));
    }
    /* the program's own labels (asm { } blocks, import asm): those without @ */
    for (size_t i = 0; i < z51_asm_symbol_count(r->as); i++) {
        int32_t v;
        const char *n = z51_asm_symbol_at(r->as, i, &v);
        if (!n || strchr(n, '@') || strchr(n, '.')) {
            continue;
        }
        bool known = false;
        for (int k = 0; k < r->nsyms && !known; k++) {
            known = r->syms[k]->label && !strcmp(r->syms[k]->label, n);
        }
        if (!known) {
            core_strbuf_append_fmt(&b, "%s = $%04X ; label, 0, -, , 0,\n", n,
                                   (unsigned)(v & 0xFFFF));
        }
    }
    /* the labels of the functions' asm: fn.name */
    for (int i = 0; i < r->nfns; i++) {
        const Z51Fn *f = r->fns[i];
        for (int k = 0; k < f->nlabels; k++) {
            const char *l = z51_strf((Z51 *)r, "%s.%s", f->s->label, f->labels[k].name);
            int32_t a = f->labels[k].name[0] == '.' ? -1 : map_addr(r, l);
            if (a >= 0) {
                core_strbuf_append_fmt(&b, "%s = $%04X ; label, 0, -, %s, 0,\n", l, (unsigned)a,
                                       map_file(r, f->unit));
            }
        }
    }
    return core_strbuf_detach(&b);
}

/* ---------------------------------------------------------------- the memory's summary */

/* After the summary's first `k` bytes: a line for each bank the program has. */
static size_t bank_summary(const Z51 *r, char *out, size_t cap, size_t k)
{
    for (int b = 0; b < Z51_BANK_COUNT && r->banks; b++) {
        int32_t be;
        char le[16];
        snprintf(le, sizeof le, "@bank%d.end", b);
        if (!z51_asm_symbol(r->as, le, &be) || k >= cap) {
            continue;
        }
        Z51PieceTotals t;
        z51_piece_totals(r, b, &t);
        long used = be - r->profile->banks->window, size = r->profile->banks->size;
        k += (size_t)snprintf(out + k, cap - k,
                              "Bank %d, %ld of %ld bytes: code %ld, data %ld; %ld free\n", b,
                              used, size, used - t.bytes[Z51_PIECE_DATA],
                              (long)t.bytes[Z51_PIECE_DATA], size - used);
    }
    return k < cap ? k : cap - 1;
}

/* What the memory left above the program is: the Z80's stack; a 6502's stack is page 1 */
static const char *free_what(const Z51 *r)
{
    return r->profile->cpu == Z51_CPU_6502 ? "free" : "free for the stack";
}

/* the code in [from, to) and in the holes: the constants (data) among it left out */
static long code_bytes(const Z51 *r, const Z51PieceTotals *t, int32_t from, int32_t to)
{
    return z51_span(r, from, to) + t->in_holes[Z51_PIECE_CODE] -
           (t->bytes[Z51_PIECE_DATA] - t->in_holes[Z51_PIECE_DATA]);
}

/* With the code in the ROM: the ROM (the code with the start-up, the constants with those in
 * the vectors' holes, the variables' values) and the RAM. */
static size_t rom_summary(const Z51 *r, char *out, size_t cap)
{
    enum { CODE_END, INIT, START, ROM_END, DATA, DATA_END, COMMON_END, LABELS };
    static const char *const NAMES[LABELS] = { "@code.end", "@init",     "@start",     "@rom.end",
                                               "@data",     "@data.end", "@common.end" };
    int32_t v[LABELS];
    for (size_t i = 0; i < LABELS; i++) {
        if (!z51_asm_symbol(r->as, NAMES[i], &v[i])) {
            return 0;
        }
    }
    Z51PieceTotals t;
    z51_piece_totals(r, -1, &t);
    long code = code_bytes(r, &t, r->org, v[CODE_END]) + (v[ROM_END] - v[START]);
    int32_t top = z51_memory_top(r);
    int k = snprintf(out, cap,
                     "ROM %04Xh-%04Xh, %ld bytes: code %ld, constants %ld, values %ld; "
                     "RAM %04Xh-%04Xh, %ld bytes: data %ld, locals %ld; %ld %s (up to %04Xh)\n",
                     (unsigned)r->profile->rom_start, (unsigned)(v[ROM_END] - 1),
                     (long)(v[ROM_END] - r->profile->rom_start), code,
                     (long)t.bytes[Z51_PIECE_DATA], (long)(v[START] - v[INIT]), (unsigned)v[DATA],
                     (unsigned)(v[COMMON_END] - 1), (long)(v[COMMON_END] - v[DATA]),
                     (long)(v[DATA_END] - v[DATA]), (long)r->overlay, (long)(top - v[COMMON_END]),
                     free_what(r), (unsigned)(top - 1));
    return k < 0 ? 0 : bank_summary(r, out, cap, (size_t)k < cap ? (size_t)k : cap - 1);
}

size_t z51_memory_summary(const Z51 *r, char *out, size_t cap)
{
    if (!r->as || !cap) {
        return 0;
    }
    if (r->in_rom) {
        return rom_summary(r, out, cap);
    }
    out[0] = 0;
    int32_t end, vars, data_end;
    if (!z51_asm_symbol(r->as, "@common.end", &end) || !z51_asm_symbol(r->as, "@vars", &vars) ||
        !z51_asm_symbol(r->as, "@data.end", &data_end)) {
        return 0;
    }
    int32_t org = r->org, top = z51_memory_top(r), start = z51_start(r);
    Z51PieceTotals t;
    z51_piece_totals(r, -1, &t);
    long all = z51_span(r, org, end),
         code = code_bytes(r, &t, r->im2_table >= 0 ? r->im2_jp : start, vars),
         data = t.bytes[Z51_PIECE_DATA] + z51_span(r, vars, data_end), locals = r->overlay, tail;
    if (r->im2_table >= 0) {
        tail = 257 + t.holes_empty; /* first: the table and the holes left round it */
    } else {
        bool apart = t.locals_in_hole || r->fast_locals;
        tail = z51_span(r, data_end, end) - (apart ? 0 : locals); /* after the data */
    }
    size_t k =
        (size_t)snprintf(out, cap, "Memory %04Xh-%04Xh, %ld bytes: code %ld, data %ld, locals %ld",
                         (unsigned)org, (unsigned)(end - 1), all, code, data, locals);
    if (tail > 0 && k < cap) {
        k += (size_t)snprintf(out + k, cap - k, ", %s %ld", z51_startup(r)->tail_name, tail);
    }
    if (k < cap) {
        k += (size_t)snprintf(out + k, cap - k, "; %ld %s (up to %04Xh)\n", (long)(top - end),
                              free_what(r), (unsigned)(top - 1));
    }
    return bank_summary(r, out, cap, k);
}
