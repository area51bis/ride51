/*
 * z51/z51_pass_known.c - Pass: values already in a register.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- values already in a register
 *
 * Along straight code, which local each of A, HL, DE, BC holds (after LD (x),r or LD r,(x)); a load
 * of the value a register already holds goes. Only locals (fn.name): a global may change behind the
 * code's back (the interrupt, the hardware), and Z51 has no volatile. What is forgotten: everything
 * at a label, a call, a write through a pointer; a register when an instruction may change it.
 * Memory is written as before: the debugger sees the same values. */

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

/* an asm { } line for loads_pass: the registers it changes no longer hold their locals; it may
 * load one (LD r,(x)) or store one (LD (x),r). Anything not plainly a Z80 instruction (db, an
 * address the compiler cannot name), a write through a pointer, a jump away: nothing is held */
static void asm_held(const char *l, char held[][128])
{
    static const char *const RN[Z51_HV_N] = { "a", "hl", "de", "bc" };
    char t[300], lt[300], mn[16];
    bool plain = z51_plain_asm(l, t, lt, sizeof t);
    const char *ops = lt;
    if (plain) {
        z51_split_insn(lt, mn, sizeof mn, &ops);
    }
    char x[128], rg[8];
    int used = 0, q = -1;
    if (plain && sscanf(lt, "\tld %7[a-z],(%127[^)])%n", rg, x, &used) == 2 && !lt[used]) {
        for (int k = 0; k < Z51_HV_N; k++) {
            if (!strcmp(rg, RN[k])) {
                q = k;
            }
        }
        int ch = z51_insn_changes(lt);
        for (int k = 0; k < Z51_HV_N; k++) {
            if (ch < 0 || ch & 1 << k) {
                held[k][0] = 0;
            }
        }
        snprintf(x, sizeof x, "%.*s", (int)strlen(x),
                 t + 4 + strlen(rg) + 2); /* the name as written */
        if (q >= 0 && strchr(x, '+') == NULL && strchr(x, '.') && x[0] != '@') {
            snprintf(held[q], 128, "%s", x); /* a local: fn.name */
        }
        return;
    }
    used = 0;
    if (plain && sscanf(lt, "\tld (%127[^)]),%7[a-z]%n", x, rg, &used) == 2 && !lt[used]) {
        bool reg = !strcmp(x, "hl") || !strcmp(x, "de") || !strcmp(x, "bc") ||
                   !strncmp(x, "ix", 2) || !strncmp(x, "iy", 2) || !strcmp(x, "sp");
        if (!reg) {
            char base[128];
            snprintf(base, sizeof base, "%.*s", (int)strlen(x), t + 5); /* the name as written */
            char *plus = strchr(base, '+');
            if (plus) {
                *plus = 0;
            }
            bool name = (isalpha((unsigned char)base[0]) || base[0] == '_') && !strstr(base, ".@");
            for (const char *c = base; *c && name; c++) {
                name = z51_ident_char(*c) || *c == '.' || *c == '@';
            }
            if (!name) {
                plain = false; /* an address: it may be any variable */
            } else {
                size_t bn = strlen(base);
                for (int k = 0; k < Z51_HV_N;
                     k++) { /* (any case: a name the assembler may read as this one) */
                    bool same = held[k][0] && strlen(held[k]) >= bn;
                    for (size_t c = 0; same && c < bn; c++) {
                        same = z51_lower(held[k][c]) == z51_lower(base[c]);
                    }
                    if (same) {
                        held[k][0] = 0;
                    }
                }
                for (int k = 0; k < Z51_HV_N; k++) {
                    if (!strcmp(rg, RN[k])) {
                        q = k;
                    }
                }
                if (q >= 0 && !plus) {
                    snprintf(held[q], 128, "%s", base);
                }
                return;
            }
        }
    }
    bool away = plain && (!strcmp(mn, "ret") || !strcmp(mn, "reti") || !strcmp(mn, "retn") ||
                          ((!strcmp(mn, "jp") || !strcmp(mn, "jr")) && !strchr(lt, ',')));
    if (!plain || away || insn_writes_through(lt)) {
        for (int k = 0; k < Z51_HV_N; k++) {
            held[k][0] = 0;
        }
        return;
    }
    int ch = z51_insn_changes(lt);
    for (int k = 0; k < Z51_HV_N; k++) {
        if (ch < 0 || ch & 1 << k) {
            held[k][0] = 0;
        }
    }
}

void z51_loads_pass(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    static const char *const RN[Z51_HV_N] = { "a", "hl", "de", "bc" };
    char held[Z51_HV_N][128];
    for (int q = 0; q < Z51_HV_N; q++) {
        held[q][0] = 0;
    }
    for (int i = 0; i < L.n; i++) {
        char *l = L.text[i];
        if (!l || z51_is_comment(l)) {
            continue;
        }
        if (z51_is_label(l)) {
            for (int q = 0; q < Z51_HV_N; q++) {
                held[q][0] = 0;
            }
            continue;
        }
        if (own[i]) { /* an asm { } line: what it changes, it is never changed */
            asm_held(l, held);
            continue;
        }
        char x[128], rg[8];
        int used = 0;
        /* LD r,(x): already there? */
        if (sscanf(l, "\tld %7[a-z],(%127[^)])%n", rg, x, &used) == 2 && !l[used] &&
            strchr(x, '+') == NULL && strchr(x, '.') && x[0] != '@') { /* a local: fn.name */
            int q = -1;
            for (int k = 0; k < Z51_HV_N; k++) {
                if (!strcmp(rg, RN[k])) {
                    q = k;
                }
            }
            if (q >= 0) {
                if (!strcmp(held[q], x)) {
                    z51_drop(&L, i);
                    continue;
                }
                snprintf(held[q], sizeof held[q], "%s", x);
                continue;
            }
        }
        /* LD (x),r: r holds x; others that held x (or a part of it) are stale */
        used = 0;
        if (sscanf(l, "\tld (%127[^)]),%7[a-z]%n", x, rg, &used) == 2 && !l[used] &&
            strcmp(x, "hl") && strcmp(x, "de") && strcmp(x, "bc") && strncmp(x, "ix", 2) &&
            strncmp(x, "iy", 2)) {
            char base[128];
            snprintf(base, sizeof base, "%s", x);
            char *plus = strchr(base, '+');
            if (plus) {
                *plus = 0;
            }
            for (int k = 0; k < Z51_HV_N; k++) {
                if (held[k][0] && !strncmp(held[k], base, strlen(base))) {
                    held[k][0] = 0;
                }
            }
            int q = -1;
            for (int k = 0; k < Z51_HV_N; k++) {
                if (!strcmp(rg, RN[k])) {
                    q = k;
                }
            }
            if (q >= 0 && !plus) {
                snprintf(held[q], sizeof held[q], "%s", x);
            }
            continue;
        }
        if (insn_writes_through(l)) {
            for (int q = 0; q < Z51_HV_N; q++) {
                held[q][0] = 0;
            }
            continue;
        }
        int ch = z51_insn_changes(l);
        for (int q = 0; q < Z51_HV_N; q++) {
            if (ch < 0 || ch & 1 << q) {
                held[q][0] = 0;
            }
        }
        /* a jump that leaves: what follows is reached from elsewhere (a label clears it anyway) */
        char mn[16];
        const char *ops;
        if (z51_split_insn(l, mn, sizeof mn, &ops) && (!strcmp(mn, "ret") || !strcmp(mn, "reti"))) {
            for (int q = 0; q < Z51_HV_N; q++) {
                held[q][0] = 0;
            }
        }
    }
    core_free(own);
    z51_join_out(r, &L);
}
