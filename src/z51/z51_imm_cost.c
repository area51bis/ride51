/*
 * z51/z51_imm_cost.c - What imm parameters cost (D-071): the program compiled again with imm
 * left out of its Z51 functions (asm fns keep theirs: their code is the user's), and each such
 * function's code compared in the two programs.
 *
 * A function's code is weighed as assembled (z80isa, each instruction's fewest T-states): what
 * runs once a call (the instructions outside its loops) and what runs once a loop turn (those
 * inside one: between a backward jump and its target); and its calls' code (between ;@imm call
 * and ;@end imm call: the arguments, the stores into the places, the call), on average per
 * call written. With a call's difference c and a turn's t:
 *   c >= 0 and t >= 0 (not both 0): imm is slower at any count of turns, a warning;
 *   otherwise information: what it saves (c, t <= 0), or from how many turns a call it pays
 *   (c > 0 > t), or up to how many (t > 0 > c).
 * Limits: the loops of a function are added as one (a nested loop's turn is counted as an outer
 * one's), every branch of the code once, and each call written as often as the others.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "z80isa/z80isa.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    int call;  /* the calls' code, every call written */
    int calls; /* calls written */
    int once;  /* the function's code outside its loops */
    int turn;  /* inside them */
} Weight;

typedef struct {
    uint16_t address;
    int tstates;
    int32_t back; /* a backward jump's target (in the function); -1 none */
} Insn;

/* the instructions of the assembled lines [address lo, hi), or of listing lines [from, to) */
static Insn *instructions(const Z51 *r, int32_t lo, int32_t hi, int from, int to, int *n)
{
    Insn *v = NULL;
    int cap = 0;
    *n = 0;
    for (size_t k = 0; k < z51_asm_line_count(r->as); k++) {
        const Z51AsmLine *l = z51_asm_line_at(r->as, k);
        bool in = from >= 0 ? l->file == 0 && l->line > from && l->line < to
                            : l->address >= lo && l->address < hi;
        if (!in || !l->length) {
            continue;
        }
        const uint8_t *mem = z51_line_code(r, l);
        for (unsigned off = 0; off < l->length;) {
            Z80IsaInsn ins;
            uint16_t at = (uint16_t)(l->address + off);
            size_t len = z80isa_decode(mem + off, l->length - off, at, &ins);
            if (!len) {
                break;
            }
            v = z51_grow(v, &cap, *n + 1, sizeof *v);
            v[*n].address = at;
            v[*n].tstates = ins.tstates < ins.tstates_taken ? ins.tstates : ins.tstates_taken;
            v[*n].back = ins.flow == Z80ISA_FLOW_JUMP && ins.has_target && ins.target <= at &&
                                 ins.target >= lo && from < 0
                             ? ins.target
                             : -1;
            (*n)++;
            off += (unsigned)len;
        }
    }
    return v;
}

/* the listing's lines (1-based) of each call of `label`, weighed */
static void weigh_calls(const Z51 *r, const char *label, Weight *w)
{
    char start[300];
    snprintf(start, sizeof start, ";@imm call %s", label);
    const char *p = r->out ? r->out : "";
    int line = 1, from = -1;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n == strlen(start) && !strncmp(p, start, n)) {
            from = line;
        } else if (from >= 0 && n == 14 && !strncmp(p, ";@end imm call", n)) {
            int k;
            Insn *v = instructions(r, 0, 0, from, line, &k);
            for (int i = 0; i < k; i++) {
                w->call += v[i].tstates;
            }
            core_free(v);
            w->calls++, from = -1;
        }
        p = e ? e + 1 : p + n;
        line++;
    }
}

static bool weigh(Z51 *r, const Z51Fn *f, Weight *w)
{
    int32_t lo, hi;
    memset(w, 0, sizeof *w);
    if (!z51_asm_symbol(r->as, f->s->label, &lo) ||
        !z51_asm_symbol(r->as, z51_strf(r, "%s.@end", f->s->label), &hi)) {
        return false;
    }
    int n;
    Insn *v = instructions(r, lo, hi, -1, -1, &n);
    for (int i = 0; i < n; i++) {
        bool looped = false; /* a backward jump at it or after it, to it or before it */
        for (int j = i; j < n && !looped; j++) {
            looped = v[j].back >= 0 && v[j].back <= v[i].address;
        }
        *(looped ? &w->turn : &w->once) += v[i].tstates;
    }
    core_free(v);
    weigh_calls(r, f->s->label, w);
    return true;
}

static const Z51Fn *fn_named(const Z51 *r, const char *name)
{
    for (int i = 0; i < r->nfns; i++) {
        if (!strcmp(r->fns[i]->s->name, name)) {
            return r->fns[i];
        }
    }
    return NULL;
}

/* what imm makes of `f`: a call `c` T-states slower, a loop turn `t` */
static void tell(Z51 *r, const Z51Fn *f, int c, int t)
{
    Z51SourcePos at = z51_unit_pos(r, f->unit, f->s->line);
    const char *name = f->s->name;
    if (c >= 0 && t >= 0) {
        if (c || t) {
            z51_diag_file(r, Z51_D_IMM_SLOWER, at.file, at.line, f->s->col,
                          "%s is faster without imm: %+d T-states a call, %+d a loop turn", name,
                          c, t);
        }
    } else if (c <= 0 && t <= 0) {
        z51_info_file(r, at.file, at.line, f->s->col,
                      "%s's imm saves %d T-states a call and %d a loop turn", name, -c, -t);
    } else if (c > 0) {
        z51_info_file(r, at.file, at.line, f->s->col,
                      "%s's imm pays from %d loop turn%s a call: %+d T-states a call, %+d a turn",
                      name, c / -t + 1, c / -t + 1 == 1 ? "" : "s", c, t);
    } else {
        z51_info_file(r, at.file, at.line, f->s->col,
                      "%s's imm pays up to %d loop turn%s a call: %+d T-states a call, %+d a turn",
                      name, (-c + t - 1) / t - 1, (-c + t - 1) / t - 1 == 1 ? "" : "s", c, t);
    }
}

void z51_imm_weigh(Z51 *r, int file)
{
    bool any = false;
    for (int i = 0; i < r->nfns && !any; i++) {
        any = r->fns[i]->imm_fn && !r->fns[i]->is_asm && z51_has_imm(r->fns[i]);
    }
    if (!any || r->imm_plain) {
        return;
    }
    Z51 *plain = z51_create(r->reader, r->reader_user);
    plain->imm_plain = true;
    plain->org = r->org, plain->optimize = r->optimize, plain->profile = r->profile;
    plain->org_set = r->org_set;
    for (int i = 0; i < r->npaths; i++) {
        z51_add_path(plain, r->paths[i]);
    }
    plain->nlibrary = r->nlibrary;
    for (int i = 0; i < r->ndefs; i++) { /* the command line's */
        const Z51Define *d = &r->defs[i];
        if (d->unit < 0) {
            z51_add_define(plain, d->name, strlen(d->name), d->has_value, d->value, -1, 0);
        }
    }
    const Z51SourceFile *src = &r->files[file];
    char *text = core_alloc(src->len + 1);
    memcpy(text, src->text, src->len);
    text[src->len] = 0;
    if (z51_compile_unit(plain, z51_add_file(plain, src->path, text, src->len))) {
        for (int i = 0; i < r->nfns; i++) {
            const Z51Fn *f = r->fns[i], *g = fn_named(plain, f->s->name);
            Weight a, b;
            if (f->is_asm || !z51_has_imm(f) || !g || !weigh(r, f, &a) || !weigh(plain, g, &b) ||
                !a.calls || a.calls != b.calls) {
                continue;
            }
            int c = (a.call - b.call) / a.calls + (a.once - b.once);
            tell(r, f, c, a.turn - b.turn);
        }
    }
    z51_destroy(plain);
}
