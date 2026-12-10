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
            const char *t = NULL;
            if (!strncmp(p, "\tcall ", 6)) {
                t = p + 6;
            } else if (!strncmp(p, "\tjp ", 4)) {
                t = p + 4;
            } else if (!strncmp(p, "\tjr ", 4)) {
                t = p + 4;
            }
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

/* The bytes from `from` to `to`, the banks' window left out when it is between (D-087). */
static long span(const Z51 *r, int32_t from, int32_t to)
{
    long n = to - from;
    if (z51_bank_hole(r) && from <= r->profile->banks->window &&
        to >= r->profile->banks->window + 0x4000) {
        n -= 0x4000;
    }
    return n;
}

/* With the code in the ROM: the ROM (the code with the start-up, the constants with those in
 * the vectors' holes, the variables' values) and the RAM. */
static size_t rom_summary(const Z51 *r, char *out, size_t cap)
{
    static const char *const LABELS[] = { "@code.end", "@init", "@consts", "@start", "@rom.end",
                                          "@data", "@data.end", "@common.end" };
    int32_t v[8];
    for (size_t i = 0; i < CORE_ARRAY_COUNT(LABELS); i++) {
        if (!z51_asm_symbol(r->as, LABELS[i], &v[i])) {
            return 0;
        }
    }
    long code = (v[0] - r->org) + (v[4] - v[3]), consts = (v[3] - v[2]) + r->im2_vars;
    int32_t top = z51_memory_top(r);
    int k = snprintf(out, cap,
                     "ROM 0000h-%04Xh, %ld bytes: code %ld, constants %ld, values %ld; "
                     "RAM %04Xh-%04Xh, %ld bytes: data %ld, locals %ld; %ld free for the stack "
                     "(up to %04Xh)\n",
                     (unsigned)(v[4] - 1), (long)v[4], code, consts, (long)(v[2] - v[1]),
                     (unsigned)v[5], (unsigned)(v[7] - 1), (long)(v[7] - v[5]),
                     (long)(v[6] - v[5]), (long)r->overlay, (long)(top - v[7]),
                     (unsigned)(top - 1));
    return k < 0 ? 0 : (size_t)k < cap ? (size_t)k : cap - 1;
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
    int32_t end, data, data_end;
    if (!z51_asm_symbol(r->as, "@common.end", &end) || !z51_asm_symbol(r->as, "@data", &data) ||
        !z51_asm_symbol(r->as, "@data.end", &data_end)) {
        return 0;
    }
    int32_t org = r->org, top = z51_memory_top(r), start = z51_start(r);
    long all = span(r, org, end), code = span(r, r->im2_table >= 0 ? r->im2_jp : start, data),
         vars = span(r, data, data_end) + r->im2_vars, locals = r->overlay, im2;
    if (r->im2_table >= 0) {
        im2 = 257 + r->im2_lost; /* first: the table and the holes left round it */
    } else {
        im2 = span(r, data_end, end) - (r->locals_in_hole ? 0 : locals); /* after the data */
    }
    size_t k =
        (size_t)snprintf(out, cap, "Memory %04Xh-%04Xh, %ld bytes: code %ld, data %ld, locals %ld",
                         (unsigned)org, (unsigned)(end - 1), all, code, vars, locals);
    if (im2 > 0 && k < cap) {
        k += (size_t)snprintf(out + k, cap - k, ", %s %ld", z51_startup(r)->tail_name, im2);
    }
    if (k < cap) {
        k += (size_t)snprintf(out + k, cap - k, "; %ld free for the stack (up to %04Xh)\n",
                              (long)(top - end), (unsigned)(top - 1));
    }
    for (int b = 0; b < 8 && r->banks; b++) {
        int32_t bd, be;
        char ld[16], le[16];
        snprintf(ld, sizeof ld, "@bank%d.data", b), snprintf(le, sizeof le, "@bank%d.end", b);
        if (!z51_asm_symbol(r->as, ld, &bd) || !z51_asm_symbol(r->as, le, &be) || k >= cap) {
            continue;
        }
        long window = r->profile->banks->window, used = be - window;
        k += (size_t)snprintf(out + k, cap - k,
                              "Bank %d, %ld of 16384 bytes: code %ld, data %ld; %ld free\n", b,
                              used, (long)(bd - window), (long)(be - bd), 16384 - used);
    }
    return k < cap ? k : cap - 1;
}
