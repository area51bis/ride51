/*
 * z51/z51_pass_known.c - Pass: values already in a register.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- values already in a register
 *
 * Along straight code, which variable each of A, HL, DE, BC holds (after LD (x),r or LD r,(x)); a
 * load of the value a register already holds goes. Locals (fn.name), and the globals nothing can
 * change behind the code's back (quiet_globals): not at a fixed address (the hardware's, maybe),
 * not named by the interrupt's code, their address never taken. What is forgotten: everything at
 * a label, a call, a write through a pointer or to a number's address; a register when an
 * instruction may change it. Memory is written as before: the debugger sees the same values. */

static int by_name(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

/* the globals the loads may keep (sorted labels, *n of them) */
static const char **quiet_globals(Z51 *r, Z51Lines *L, int *n)
{
    Z51Routines RT = z51_scan_routines(r, L);
    Z51NameIndex names = z51_name_index(L);
    const char **out = core_alloc(sizeof(char *) * (size_t)(r->nsyms ? r->nsyms : 1));
    *n = 0;
    for (int i = 0; i < r->nsyms; i++) {
        const Z51Sym *v = r->syms[i];
        if (v->kind != Z51_S_VAR || v->at || !v->label) {
            continue;
        }
        int first, count = z51_name_lines(&names, v->label, &first);
        bool quiet = true;
        for (int c = 0; c < count && quiet; c++) {
            int j = z51_name_line(&names, first + c);
            const char *l = L->text[j], *at = l ? z51_find_name(l, v->label) : NULL;
            if (!at || z51_is_comment(l) || (z51_is_label(l) && at == l)) {
                continue; /* (its own label, its data) */
            }
            quiet = at > l && at[-1] == '('; /* read or written there: not its address */
            for (int q = 0; q < RT.n && quiet; q++) {
                quiet = !(j >= RT.rs[q].from && j < RT.rs[q].to && RT.rs[q].f &&
                          (RT.rs[q].f->reach & 2));
            }
        }
        if (quiet) {
            out[(*n)++] = v->label;
        }
    }
    qsort(out, (size_t)*n, sizeof *out, by_name);
    z51_name_index_free(&names);
    z51_free_routines(&RT);
    return out;
}

/* may the loads keep x: a local's place (fn.name), or a quiet global */
static bool kept_name(const char *x, const char **quiet, int nquiet)
{
    if (strchr(x, '+')) {
        return false;
    }
    if (strchr(x, '.') && x[0] != '@') {
        return true;
    }
    return nquiet && bsearch(&x, quiet, (size_t)nquiet, sizeof *quiet, by_name);
}

/* which of A, HL, DE, BC an instruction may change (a bit each); -1: everything */
int z51_insn_changes(const char *l)
{
    char mn[16];
    const char *ops;
    if (!z51_split_insn(l, mn, sizeof mn, &ops)) {
        return 0;
    }
    char o[96];
    snprintf(o, sizeof o, "%s", ops);
    for (char *q = o; *q; q++) {
        if (*q == ';') {
            *q = 0;
        } else {
            *q = (char)z51_lower(*q);
        }
    }
    size_t on = strlen(o);
    while (on && (o[on - 1] == ' ' || o[on - 1] == '\t')) {
        o[--on] = 0;
    }
    if (!strcmp(mn, "call") || !strcmp(mn, "rst") || !strcmp(mn, "exx") ||
        (!strncmp(mn, "ld", 2) && strlen(mn) > 2) ||
        (!strncmp(mn, "cp", 2) && strlen(mn) > 2 && strcmp(mn, "cpl")) || !strcmp(mn, "halt") ||
        !strncmp(mn, "ot", 2) || (!strncmp(mn, "in", 2) && strlen(mn) > 2 && strcmp(mn, "inc")) ||
        !strcmp(mn, "outi") || !strcmp(mn, "outd")) {
        return -1; /* a call, block instructions (LDI, CPIR, INI...; not INC, CPL): anything */
    }
    if (!strcmp(mn, "rld") || !strcmp(mn, "rrd")) {
        return 1 << Z51_HV_A;
    }
    const char *ix = strstr(o, "(i");
    if (ix && strchr(ix, ')') &&
        strchr(strchr(ix, ')'), ',')) {               /* rlc (ix+d),b: a copy in a register too */
        return !strcmp(mn, "ld") && ix == o ? 0 : -1; /* (LD (IX+d),r writes memory only) */
    }
    if (!strcmp(mn, "ex")) {
        return strstr(o, "de")   ? 1 << Z51_HV_DE | 1 << Z51_HV_HL
               : strstr(o, "hl") ? 1 << Z51_HV_HL
                                 : 1 << Z51_HV_A;
    }
    if (!strcmp(mn, "djnz")) {
        return 1 << Z51_HV_BC;
    }
    if (!strcmp(mn, "push") || !strcmp(mn, "jr") || !strcmp(mn, "jp") || !strcmp(mn, "ret") ||
        !strcmp(mn, "out") || !strcmp(mn, "di") || !strcmp(mn, "ei") || !strcmp(mn, "nop") ||
        !strcmp(mn, "scf") || !strcmp(mn, "ccf")) {
        return 0;
    }
    if (!strcmp(mn, "cp") || !strcmp(mn, "bit")) {
        return 0;
    }
    /* the destination: the first operand (ld, pop, inc, dec, add hl..., shifts, set, res, in) */
    const char *comma = strchr(o, ',');
    char dst[32];
    snprintf(dst, sizeof dst, "%.*s", (int)(comma ? comma - o : (long)strlen(o)), o);
    if ((!strcmp(mn, "set") || !strcmp(mn, "res")) && comma) {
        snprintf(dst, sizeof dst, "%s", comma + 1);
    }
    static const char *const aimplicit[] = { "add",  "adc", "sub", "sbc", "and",
                                             "or",   "xor", "neg", "cpl", "rlca",
                                             "rrca", "rla", "rra", "daa", NULL };
    int m = 0;
    for (int i = 0; aimplicit[i]; i++) {
        if (!strcmp(mn, aimplicit[i])) {
            m |= 1 << Z51_HV_A;
        }
    }
    if (!strcmp(dst, "a")) {
        m |= 1 << Z51_HV_A;
    }
    if (!strcmp(dst, "hl") || !strcmp(dst, "h") || !strcmp(dst, "l")) {
        m |= 1 << Z51_HV_HL;
    }
    if (!strcmp(dst, "de") || !strcmp(dst, "d") || !strcmp(dst, "e")) {
        m |= 1 << Z51_HV_DE;
    }
    if (!strcmp(dst, "bc") || !strcmp(dst, "b") || !strcmp(dst, "c")) {
        m |= 1 << Z51_HV_BC;
    }
    if (!strcmp(dst, "af")) {
        m |= 1 << Z51_HV_A;
    }
    if ((!strcmp(mn, "add") || !strcmp(mn, "adc") || !strcmp(mn, "sbc")) && !strncmp(o, "hl", 2)) {
        m = 1 << Z51_HV_HL;
    }
    if ((!strcmp(mn, "add") || !strcmp(mn, "adc") || !strcmp(mn, "sbc")) && !strncmp(o, "ix", 2)) {
        m = 0;
    }
    return m;
}

/* does an instruction write memory other than through LD (x),r? (a pointer: it may be any variable)
 */
static bool insn_writes_through(const char *l)
{
    char mn[16];
    const char *ops;
    if (!z51_split_insn(l, mn, sizeof mn, &ops)) {
        return false;
    }
    if (!strcmp(mn, "ldir") || !strcmp(mn, "lddr") || !strcmp(mn, "ldi") || !strcmp(mn, "ldd") ||
        !strcmp(mn, "call") || !strcmp(mn, "rst") || !strcmp(mn, "rld") || !strcmp(mn, "rrd")) {
        return true;
    }
    const char *comma = strchr(ops, ',');
    if ((!strcmp(mn, "set") || !strcmp(mn, "res")) && comma && comma[1] == '(') {
        return true; /* set n,(hl) */
    }
    if (!strncmp(ops, "(hl)", 4) || !strncmp(ops, "(de)", 4) || !strncmp(ops, "(bc)", 4) ||
        !strncmp(ops, "(ix", 3) || !strncmp(ops, "(iy", 3) || !strncmp(ops, "(sp)", 4)) {
        return strcmp(mn, "cp") && strcmp(mn, "bit") && strcmp(mn, "jp");
    }
    return false;
}

/* an asm { } line as the compiler writes its own: "\tmn ops", the operands without spaces or the
 * comment, their names as they are (t) and all in lower case (lt); false when it is not plainly one
 * Z80 instruction (db, several on a line, a string) */
bool z51_plain_asm(const char *l, char *t, char *lt, size_t cap)
{
    static const char *const known[] = {
        "ld",   "push", "pop",  "ex",   "exx",  "ldi",  "ldir", "ldd",  "lddr", "cpi",
        "cpir", "cpd",  "cpdr", "add",  "adc",  "sub",  "sbc",  "and",  "or",   "xor",
        "cp",   "inc",  "dec",  "daa",  "cpl",  "neg",  "ccf",  "scf",  "nop",  "halt",
        "di",   "ei",   "im",   "rlca", "rla",  "rrca", "rra",  "rlc",  "rl",   "rrc",
        "rr",   "sla",  "sra",  "sll",  "sli",  "srl",  "rld",  "rrd",  "bit",  "set",
        "res",  "jp",   "jr",   "djnz", "call", "ret",  "reti", "retn", "rst",  "in",
        "ini",  "inir", "ind",  "indr", "out",  "outi", "otir", "outd", "otdr", NULL
    };
    char mn[16];
    const char *ops;
    bool plain = false;
    t[0] = lt[0] = 0;
    if (z51_split_insn(l, mn, sizeof mn, &ops) && !strchr(l, ':')) { /* (one instruction a line) */
        for (int k = 0; known[k] && !plain; k++) {
            plain = !strcmp(mn, known[k]);
        }
    }
    if (!plain) {
        return false;
    }
    size_t n = (size_t)snprintf(t, cap, "\t%s ", mn);
    for (const char *c = ops; *c && *c != ';' && n + 1 < cap; c++) {
        if (*c == '"' || *c == '\'') {
            return false; /* (a string, a character: not a load of a name) */
        }
        if (*c != ' ' && *c != '\t') {
            t[n++] = *c;
        }
    }
    while (n && t[n - 1] == ' ') {
        n--; /* (no operands) */
    }
    t[n] = 0;
    for (size_t k = 0; k <= n; k++) {
        lt[k] = (char)z51_lower(t[k]);
    }
    return true;
}

/* what a register holds: up to two variables' values (the one it was loaded from, the one it was
 * stored into) */
typedef struct {
    char name[2][128];
} Held;

static const char *const HELD_REGS[Z51_HV_N] = { "a", "hl", "de", "bc" };

static int held_reg(const char *rg)
{
    for (int k = 0; k < Z51_HV_N; k++) {
        if (!strcmp(rg, HELD_REGS[k])) {
            return k;
        }
    }
    return -1;
}

static void held_clear(Held *h)
{
    h->name[0][0] = h->name[1][0] = 0;
}

static void held_clear_all(Held *hs)
{
    for (int k = 0; k < Z51_HV_N; k++) {
        held_clear(&hs[k]);
    }
}

/* the registers an instruction may change hold nothing */
static void held_changed(Held *hs, const char *insn)
{
    int ch = z51_insn_changes(insn);
    for (int k = 0; k < Z51_HV_N; k++) {
        if (ch < 0 || ch & 1 << k) {
            held_clear(&hs[k]);
        }
    }
}

static bool held_has(const Held *h, const char *x)
{
    return !strcmp(h->name[0], x) || !strcmp(h->name[1], x);
}

/* LD r,(x): r holds x only */
static void held_load(Held *h, const char *x)
{
    snprintf(h->name[0], sizeof h->name[0], "%s", x), h->name[1][0] = 0;
}

/* LD (x),r: r holds x too */
static void held_store(Held *h, const char *x)
{
    if (!held_has(h, x)) {
        snprintf(h->name[h->name[0][0] ? 1 : 0], sizeof h->name[0], "%s", x);
    }
}

/* x written (its name `base`, maybe a part of it): what held it (any name starting so, any case:
 * the assembler may read it as this one) is stale; base not a name (a number's address): all */
static void held_written(Held *hs, const char *base)
{
    bool name = isalpha((unsigned char)base[0]) || base[0] == '_' || base[0] == '@';
    for (const char *c = base; *c && name; c++) {
        name = z51_ident_char(*c) || *c == '.' || *c == '@';
    }
    size_t bn = strlen(base);
    for (int k = 0; k < Z51_HV_N; k++) {
        for (int s = 0; s < 2; s++) {
            const char *v = hs[k].name[s];
            bool same = v[0] && strlen(v) >= bn;
            for (size_t c = 0; same && c < bn; c++) {
                same = z51_lower(v[c]) == z51_lower(base[c]);
            }
            if (v[0] && (!name || same)) {
                held_clear(&hs[k]);
            }
        }
    }
}

/* LD (x),r with x a variable (not (HL), (IX+d)...): its name, base without +n, true */
static bool store_to(const char *l, char *x, size_t xn, char *base, size_t bn, char *rg, size_t rn,
                     bool *part)
{
    char fx[128], frg[8];
    int used = 0;
    if (sscanf(l, "\tld (%127[^)]),%7[a-z]%n", fx, frg, &used) != 2 || l[used] ||
        !strcmp(fx, "hl") || !strcmp(fx, "de") || !strcmp(fx, "bc") || !strncmp(fx, "ix", 2) ||
        !strncmp(fx, "iy", 2) || !strcmp(fx, "sp")) {
        return false;
    }
    snprintf(x, xn, "%s", fx), snprintf(base, bn, "%s", fx), snprintf(rg, rn, "%s", frg);
    char *plus = strchr(base, '+');
    *part = plus != NULL;
    if (plus) {
        *plus = 0;
    }
    return true;
}

/* an asm { } line for loads_pass: the registers it changes no longer hold their variables; it may
 * load one (LD r,(x)) or store one (LD (x),r). Anything not plainly a Z80 instruction (db, an
 * address the compiler cannot name), a write through a pointer, a jump away: nothing is held */
static void asm_held(const char *l, Held *hs, const char **quiet, int nquiet)
{
    char t[300], lt[300], mn[16];
    bool plain = z51_plain_asm(l, t, lt, sizeof t);
    const char *ops = lt;
    if (plain) {
        z51_split_insn(lt, mn, sizeof mn, &ops);
    }
    char x[128], rg[8], base[128];
    int used = 0;
    bool part;
    if (plain && sscanf(lt, "\tld %7[a-z],(%127[^)])%n", rg, x, &used) == 2 && !lt[used]) {
        int q = held_reg(rg);
        held_changed(hs, lt);
        snprintf(x, sizeof x, "%.*s", (int)strlen(x),
                 t + 4 + strlen(rg) + 2); /* the name as written */
        if (q >= 0 && kept_name(x, quiet, nquiet)) {
            held_load(&hs[q], x);
        }
        return;
    }
    if (plain && store_to(lt, x, sizeof x, base, sizeof base, rg, sizeof rg, &part)) {
        snprintf(base, sizeof base, "%.*s", (int)strcspn(t + 5, "+)"), t + 5); /* as written */
        held_written(hs, base);
        int q = held_reg(rg);
        if (q >= 0 && !part) {
            held_store(&hs[q], base);
        }
        return;
    }
    bool away = plain && (!strcmp(mn, "ret") || !strcmp(mn, "reti") || !strcmp(mn, "retn") ||
                          ((!strcmp(mn, "jp") || !strcmp(mn, "jr")) && !strchr(lt, ',')));
    if (!plain || away || insn_writes_through(lt)) {
        held_clear_all(hs);
        return;
    }
    held_changed(hs, lt);
}

void z51_loads_pass(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    Held hs[Z51_HV_N];
    held_clear_all(hs);
    int nquiet;
    const char **quiet = quiet_globals(r, &L, &nquiet);
    for (int i = 0; i < L.n; i++) {
        char *l = L.text[i];
        if (!l || z51_is_comment(l)) {
            continue;
        }
        if (z51_is_label(l)) {
            held_clear_all(hs);
            continue;
        }
        if (own[i]) { /* an asm { } line: what it changes, it is never changed */
            asm_held(l, hs, quiet, nquiet);
            continue;
        }
        char x[128], rg[8], base[128];
        int used = 0;
        bool part;
        /* LD r,(x): already there? */
        if (sscanf(l, "\tld %7[a-z],(%127[^)])%n", rg, x, &used) == 2 && !l[used] &&
            kept_name(x, quiet, nquiet) && held_reg(rg) >= 0) {
            int q = held_reg(rg);
            if (held_has(&hs[q], x)) {
                z51_drop(&L, i);
                continue;
            }
            held_load(&hs[q], x);
            continue;
        }
        /* LD (x),r: r holds x too; others that held x (or a part of it) are stale */
        if (store_to(l, x, sizeof x, base, sizeof base, rg, sizeof rg, &part)) {
            held_written(hs, base);
            int q = held_reg(rg);
            if (q >= 0 && !part) {
                held_store(&hs[q], x);
            }
            continue;
        }
        if (insn_writes_through(l)) {
            held_clear_all(hs);
            continue;
        }
        held_changed(hs, l);
        /* a jump that leaves: what follows is reached from elsewhere (a label clears it anyway) */
        char mn[16];
        const char *ops;
        if (z51_split_insn(l, mn, sizeof mn, &ops) && (!strcmp(mn, "ret") || !strcmp(mn, "reti"))) {
            held_clear_all(hs);
        }
    }
    core_free(quiet);
    core_free(own);
    z51_join_out(r, &L);
}
