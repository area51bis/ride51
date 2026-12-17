/*
 * z51/z51_debug.c - Debug information: types, globals, functions.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "m6502isa/m6502isa.h"
#include "sm83isa/sm83isa.h"
#include "w65816isa/w65816isa.h"
#include "z80isa/z80isa.h"

#include <string.h>

static int dtype_of(Z51 *r, int t)
{
    if (r->dmap[t] >= 0) {
        return r->dmap[t];
    }
    Z51TypeInfo *x = z51_ty(r, t);
    r->dtypes = z51_grow(r->dtypes, &r->capdtypes, r->ndtypes + 1, sizeof *r->dtypes);
    int d = r->ndtypes++;
    r->dmap[t] = d; /* before the parts: a struct can point to itself */
    Z51DebugType dt = { 0 };
    dt.size = x->size;
    dt.name = x->name;
    if (t == Z51_T_BOOL) {
        dt.kind = Z51_DEBUG_BOOL;
    } else if (x->kind == Z51_TY_PTR && z51_kind_of(r, x->elem) == Z51_TY_FN) {
        dt.kind = Z51_DEBUG_WORD, dt.name = NULL; /* its address */
    } else if (x->kind == Z51_TY_PTR) {
        dt.kind = Z51_DEBUG_PTR, dt.elem = dtype_of(r, x->elem);
    } else if (x->kind == Z51_TY_ARRAY) {
        dt.kind = Z51_DEBUG_ARRAY, dt.elem = dtype_of(r, x->elem), dt.n = x->n;
    } else if (x->kind == Z51_TY_STRUCT) {
        dt.kind = Z51_DEBUG_STRUCT;
        Z51DebugField *fs = z51_alloc(r, sizeof *fs * (size_t)(x->nfields ? x->nfields : 1));
        for (int i = 0; i < x->nfields; i++) {
            fs[i] = (Z51DebugField){ x->fields[i].name, dtype_of(r, x->fields[i].type),
                                     x->fields[i].off };
        }
        dt.fields = fs, dt.nfields = x->nfields;
    } else if (x->kind == Z51_TY_ENUM) {
        dt.kind = Z51_DEBUG_ENUM;
        Z51DebugValue *vs = z51_alloc(r, sizeof *vs * (size_t)(x->nvals ? x->nvals : 1));
        for (int i = 0; i < x->nvals; i++) {
            vs[i] = (Z51DebugValue){ x->vals[i].name, (int)x->vals[i].value };
        }
        dt.values = vs, dt.nvalues = x->nvals;
    } else {
        dt.kind = x->size == 2 ? Z51_DEBUG_WORD : Z51_DEBUG_BYTE;
    }
    r->dtypes[d] = dt;
    return d;
}

static bool sym_addr(Z51 *r, const Z51Sym *s, uint16_t *addr)
{
    int32_t v;
    if (s->at) {
        return *addr = (uint16_t)s->addr, true;
    }
    if (!z51_asm_symbol(r->as, s->label, &v)) {
        return false;
    }
    *addr = (uint16_t)v;
    return true;
}

static void debug_var(Z51 *r, Z51DebugVar *out, const Z51Sym *s, bool param)
{
    int t = s->type;
    *out = (Z51DebugVar){ s->name,
                          0,
                          0,
                          param,
                          z51_sym_bank(s),
                          s->reg == 7    ? "bc"
                          : s->reg == 8  ? "de"
                          : s->reg == 9  ? "ix"
                          : s->reg == 10 ? "h"
                          : s->reg == 11 ? "l"
                          : s->reg       ? z51_rg_names[s->reg - 1]
                                         : NULL,
                          0,
                          0,
                          false };
    if (s->reg && s->live && s->live <= r->nlive && r->live_lo) {
        out->live_lo = r->live_lo[s->live - 1], out->live_hi = r->live_hi[s->live - 1];
    }
    out->gone = s->gone;
    sym_addr(r, s, &out->addr);
    out->type = t;
}

/* the assembler's directives that make data, not code (no T-states) */
bool z51_is_data_line(const char *text)
{
    static const char *const DATA[] = { "db",   "dw",     "ds",    "dm",   "dz",    "dc",
                                        "defb", "defw",   "defs",  "defm", "block", "byte",
                                        "word", "incbin", "align", NULL };
    char mn[16];
    const char *ops;
    if (!z51_split_insn(text, mn, sizeof mn, &ops)) {
        return true; /* a label, a comment */
    }
    for (int i = 0; DATA[i]; i++) {
        if (!strcmp(mn, DATA[i])) {
            return true;
        }
    }
    return false;
}

const uint8_t *z51_line_code(const Z51 *r, const Z51AsmLine *l)
{
    return l->bank >= 0 && z51_in_window(r, l->address)
               ? z51_asm_bank(r->as, l->bank) + (l->address - r->profile->banks->window)
               : z51_asm_memory(r->as) + l->address;
}

/* An instruction's length and its fewest and most T-states (the 6502's and the 65816's cycles;
 * the 65816's by its widths, in native mode, D's low byte 0), by Z51Cpu */
static size_t z80_cost(const uint8_t *code, size_t avail, uint16_t at, unsigned widths, int *lo,
                       int *hi)
{
    Z80IsaInsn ins;
    CORE_UNUSED(widths);
    size_t len = z80isa_decode(code, avail, at, &ins);
    *lo = ins.tstates < ins.tstates_taken ? ins.tstates : ins.tstates_taken;
    *hi = ins.tstates < ins.tstates_taken ? ins.tstates_taken : ins.tstates;
    return len;
}

static size_t m6502_cost(const uint8_t *code, size_t avail, uint16_t at, unsigned widths, int *lo,
                         int *hi)
{
    M6502IsaInsn ins;
    CORE_UNUSED(widths);
    size_t len = m6502isa_decode(code, avail, at, &ins);
    *lo = ins.cycles, *hi = ins.cycles_max;
    return len;
}

static size_t w65816_cost(const uint8_t *code, size_t avail, uint16_t at, unsigned widths,
                          int *lo, int *hi)
{
    W65816IsaInsn ins;
    size_t len = w65816isa_decode(code, avail, at, widths, &ins);
    unsigned adds = ins.cycle_adds;
    bool m16 = !(widths & W65816ISA_M8), x16 = !(widths & W65816ISA_X8);
    *lo = ins.cycles + (m16 && adds & W65816ISA_ADD_M) + 2 * (m16 && adds & W65816ISA_ADD_M2) +
          (x16 && adds & W65816ISA_ADD_X) + (x16 && adds & W65816ISA_ADD_PAGE) +
          !!(adds & W65816ISA_ADD_NATIVE);
    *hi = *lo + (!x16 && adds & W65816ISA_ADD_PAGE) + !!(adds & W65816ISA_ADD_TAKEN);
    return len;
}

/* the SM83's machine cycles (D-154) */
static size_t sm83_cost(const uint8_t *code, size_t avail, uint16_t at, unsigned widths, int *lo,
                        int *hi)
{
    Sm83IsaInsn ins;
    CORE_UNUSED(widths);
    size_t len = sm83isa_decode(code, avail, at, &ins);
    *lo = ins.cycles < ins.cycles_taken ? ins.cycles : ins.cycles_taken;
    *hi = ins.cycles < ins.cycles_taken ? ins.cycles_taken : ins.cycles;
    return len;
}

static size_t (*const COSTS[])(const uint8_t *code, size_t avail, uint16_t at, unsigned widths,
                               int *lo, int *hi) = { z80_cost, m6502_cost, w65816_cost,
                                                     sm83_cost };
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(COSTS) == Z51_CPU_COUNT, costs_by_cpu);

/* each source line's T-states: its instructions decoded from the image (z80isa, m6502isa), a
 * copy of the line added up on its own, then the copies together: the fewest and the most */
static void build_costs(Z51 *r)
{
    typedef struct {
        int file, line, copy, lo, hi;
    } Acc;
    Acc *acc = NULL;
    int nacc = 0, capacc = 0;
    char **text = core_alloc_zero(sizeof(char *) * (size_t)(r->nmap ? r->nmap : 1));
    const char *p = r->out ? r->out : "";
    for (int i = 0; i < r->nmap && *p; i++) { /* the listing's lines */
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        text[i] = z51_str_n(r, p, n);
        p = e ? e + 1 : p + n;
    }
    for (size_t k = 0; k < z51_asm_line_count(r->as); k++) {
        const Z51AsmLine *l = z51_asm_line_at(r->as, k);
        if (l->file != 0 || l->line < 1 || l->line > r->nmap || !text[l->line - 1]) {
            continue;
        }
        Z51SourcePos at = r->map[l->line - 1];
        if (at.file < 0 || at.line <= 0 || z51_is_data_line(text[l->line - 1])) {
            continue;
        }
        const uint8_t *mem = z51_line_code(r, l);
        int lo = 0, hi = 0;
        for (unsigned off = 0; off < l->length;) {
            int ilo, ihi;
            size_t len = COSTS[r->profile->cpu](mem + off, l->length - off,
                                                (uint16_t)(l->address + off), l->widths, &ilo,
                                                &ihi);
            if (!len) {
                break;
            }
            lo += ilo, hi += ihi;
            off += (unsigned)len;
        }
        int q = nacc - 1;
        while (q >= 0 &&
               (acc[q].file != at.file || acc[q].line != at.line || acc[q].copy != at.copy)) {
            q--;
        }
        if (q < 0) {
            acc = z51_grow(acc, &capacc, nacc + 1, sizeof *acc);
            q = nacc++;
            acc[q] = (Acc){ at.file, at.line, at.copy, 0, 0 };
        }
        acc[q].lo += lo, acc[q].hi += hi;
    }
    for (int i = 0; i < nacc; i++) { /* the copies of a line together */
        int q = 0;
        while (q < r->ncosts &&
               (r->costs[q].file != acc[i].file || r->costs[q].line != acc[i].line)) {
            q++;
        }
        if (q == r->ncosts) {
            r->costs = z51_grow(r->costs, &r->capcosts, r->ncosts + 1, sizeof *r->costs);
            r->costs[r->ncosts++] = (Z51LineCost){ acc[i].file, acc[i].line, acc[i].lo, acc[i].hi };
        } else {
            r->costs[q].lo = acc[i].lo < r->costs[q].lo ? acc[i].lo : r->costs[q].lo;
            r->costs[q].hi = acc[i].hi > r->costs[q].hi ? acc[i].hi : r->costs[q].hi;
        }
    }
    core_free(acc);
    core_free(text);
}

void z51_build_debug(Z51 *r)
{
    build_costs(r);
    /* the types first (a pointer type may be made here: the map grows with them) */
    r->dmap = core_alloc(sizeof(int) * (size_t)r->ntypes);
    for (int i = 0; i < r->ntypes; i++) {
        r->dmap[i] = -1;
    }
    for (int i = 0; i < r->nsyms; i++) {
        Z51Sym *s = r->syms[i];
        if (s->kind != Z51_S_VAR || !s->needed) {
            continue;
        }
        r->dglobals = z51_grow(r->dglobals, &r->capdglobals, r->ndglobals + 1, sizeof *r->dglobals);
        Z51DebugVar *v = &r->dglobals[r->ndglobals++];
        debug_var(r, v, s, false);
        v->type = dtype_of(r, v->type);
    }
    r->dfuncs = z51_alloc(r, sizeof(Z51DebugFunc) * (size_t)(r->nfns ? r->nfns : 1));
    for (int i = 0; i < r->nfns; i++) {
        Z51Fn *f = r->fns[i];
        if (!f->reach || f->external || f->is_inline || f->is_sig) {
            continue; /* (no code of their own) */
        }
        Z51DebugFunc *d = &r->dfuncs[r->ndfuncs++];
        int32_t lo = 0, hi = 0;
        z51_asm_symbol(r->as, f->s->label, &lo);
        z51_asm_symbol(r->as, z51_strf(r, "%s.@end", f->s->label), &hi);
        Z51SourcePos p = z51_unit_pos(r, f->unit, f->s->line);
        int room = f->nlocals + f->nparams;
        Z51DebugVar *vs = z51_alloc(r, sizeof *vs * (size_t)(room ? room : 1));
        int n = 0;
        for (int q = 0; q < f->nparams; q++) { /* imm: where the code holds it (D-071) */
            if (f->params[q].imm && f->params[q].var) {
                debug_var(r, &vs[n], f->params[q].var, true);
                vs[n].type = dtype_of(r, vs[n].type);
                n++;
            }
        }
        for (int k = 0; k < f->nlocals; k++) {
            Z51Sym *s = f->locals[k];
            if (s->name[0] == '@') {
                continue; /* the compiler's own */
            }
            bool param = false;
            for (int q = 0; q < f->nparams; q++) {
                param |= f->params[q].var == s;
            }
            debug_var(r, &vs[n], s, param);
            vs[n].type = dtype_of(r, vs[n].type);
            n++;
        }
        int32_t far = -1, far_end = -1;
        bool near = z51_banks_apart(r) && z51_fn_bank(f) < 0;   /* (from a bank, D-141) */
        const char *entry = z51_strf(r, near ? "@near.%s" : "@far.%s", f->s->label);
        if (!(near ? f->m6_far & 4 : f->far) || !z51_asm_symbol(r->as, entry, &far) ||
            !z51_asm_symbol(r->as, z51_strf(r, "%s.@end", entry), &far_end)) {
            far = far_end = -1;
        }
        int far_bank = z51_banks_apart(r) ? z51_fn_bank(f) : -1;
        *d = (Z51DebugFunc){ f->s->name, (uint16_t)lo, (uint16_t)hi,   vs,          n,
                             p.file,     p.line,       z51_fn_bank(f), f->interrupt, far,
                             far_end,    far_bank };
    }
}
