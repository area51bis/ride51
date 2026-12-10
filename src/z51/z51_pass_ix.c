/*
 * z51/z51_pass_ix.c - Pass: a record's pointer in IX.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- a record's pointer in IX
 *
 * A word local the code uses as an address (LD HL,(p), maybe INC HL or LD DE,n / ADD HL,DE, then
 * (HL)) can live in IX, its accesses becoming (IX+d): LD A,(IX+4) instead of LD HL,(p) / LD DE,4 /
 * ADD HL,DE / LD A,(HL). Where HL is needed after such an access, or the pointer is used otherwise,
 * HL is made from IX (PUSH IX / POP HL); a store into it is PUSH HL / POP IX. (IX+d) costs more
 * than (HL), so it is done only where it gains, each use weighed by its loops. After regs_pass:
 * only where its locals left IXH and IXL free. */

bool z51_ops_mention_hl(const char *ops)
{
    for (const char *q = ops; *q && *q != ';'; q++) {
        if (!(*q == 'h' || *q == 'l' || *q == 'H' || *q == 'L')) {
            continue;
        }
        if (q > ops && (z51_ident_char(q[-1]) || q[-1] == '.' || q[-1] == '@')) {
            continue;
        }
        const char *e = q + 1;
        if ((*q == 'h' || *q == 'H') && (*e == 'l' || *e == 'L')) {
            e++;
        }
        if (!z51_ident_char(*e) && *e != '.' && *e != '@') {
            return true;
        }
    }
    return false;
}

/* is HL's value never read from line i on (along the code, both ways of a jump)? */
/* (the labels a search went through: one reached again adds no read to what its first visit finds)
 */
typedef struct {
    int line[24], n;
} seen_t;
static bool seen_label(seen_t *sn, int line)
{
    for (int k = 0; k < sn->n; k++) {
        if (sn->line[k] == line) {
            return true;
        }
    }
    if (sn->n < 24) {
        sn->line[sn->n++] = line;
    }
    return false;
}

static bool hl_dead_rec(Z51Lines *L, int i, int depth, seen_t *sn);
/* a RET at line i may hand its function's result back in HL (or H, L): unless the function it is
 * in, found by the label its code starts with, is known to give back nothing there (with no program
 * to look at, it may) */

/* the Z51 function a line is in, found by the label its code starts with; NULL when unknown (no
 * program, or not a function's) */
static const Z51Fn *fn_at(Z51Lines *L, int i)
{
    Z51 *r = L->r;
    for (int j = i; r && j >= 0; j--) {
        char name[300];
        if (!L->text[j] || !z51_label_name(L->text[j], name, sizeof name) || strchr(name, '.')) {
            continue;
        }
        for (int q = 0; q < r->nfns; q++) {
            if (!strcmp(r->fns[q]->s->label, name)) {
                return r->fns[q];
            }
        }
        return NULL;
    }
    return NULL;
}

/* may a RET at line i hand its function's result back in one of `mask`'s registers (Z51_RG_*)? */
static bool ret_reads(Z51Lines *L, int i, int mask)
{
    const Z51Fn *f = fn_at(L, i);
    if (!f || f->is_asm || f->interrupt || f->keeps) {
        return true;
    }
    if (f->rtype == Z51_T_VOID) {
        return false;
    }
    int rreg = f->rreg;
    if (z51_word_like(L->r, f->rtype)) {
        int m = rreg == Z51_R_NONE || rreg == Z51_R_HL ? Z51_RG_H | Z51_RG_L
                : rreg == Z51_R_DE                     ? Z51_RG_D | Z51_RG_E
                : rreg == Z51_R_BC                     ? Z51_RG_B | Z51_RG_C
                : rreg == Z51_R_IX                     ? Z51_RG_IXH | Z51_RG_IXL
                                                       : Z51_RG_ALL;
        return (m & mask) != 0;
    }
    static const struct {
        int reg, bit;
    } bytes[] = { { Z51_R_B, Z51_RG_B }, { Z51_R_C, Z51_RG_C }, { Z51_R_D, Z51_RG_D },
                  { Z51_R_E, Z51_RG_E }, { Z51_R_H, Z51_RG_H }, { Z51_R_L, Z51_RG_L } };
    for (int k = 0; k < 6; k++) {
        if (rreg == bytes[k].reg) {
            return (bytes[k].bit & mask) != 0;
        }
    }
    return false; /* in A or a flag */
}

static bool ret_reads_hl(Z51Lines *L, int i)
{
    return ret_reads(L, i, Z51_RG_H | Z51_RG_L);
}

bool z51_hl_dead_from(Z51Lines *L, int i, int depth)
{
    L->ret_aware = false;
    seen_t sn = { { 0 }, 0 };
    return hl_dead_rec(L, i, depth, &sn);
}

/* the same, a RET leaving HL dead when its function gives back nothing in HL */
bool z51_hl_dead_from_ret(Z51Lines *L, int i, int depth)
{
    L->ret_aware = true;
    seen_t sn = { { 0 }, 0 };
    return hl_dead_rec(L, i, depth, &sn);
}

/* does a call to `target` read HL? A Z51 function only with a parameter in H, L or HL, or when it
 * keeps registers (its caller may count on HL after it); the rest (runtime routines, assembly)
 * may. A Z51 function's caller never counts on HL across a call otherwise: HL is dead there. */
static bool call_reads_hl(const Z51 *r, const char *target)
{
    if (!strncmp(target, "@far.", 5)) {
        target += 5;
    }
    for (int i = 0; r && i < r->nfns; i++) {
        const Z51Fn *f = r->fns[i];
        if (strcmp(f->s->label, target)) {
            continue;
        }
        if (f->is_asm || f->external || f->keeps) {
            return true;
        }
        for (int k = 0; k < f->nparams; k++) {
            int reg = f->params[k].reg;
            if (reg == Z51_R_H || reg == Z51_R_L || reg == Z51_R_HL) {
                return true;
            }
        }
        return false;
    }
    return true;
}

static bool hl_dead_rec(Z51Lines *L, int i, int depth, seen_t *sn)
{
    if (depth > 6) {
        return false;
    }
    int written = 0; /* 1: H, 2: L, written (not read) on the way */
    for (int steps = 0; i >= 0 && i < L->n; i++) {
        const char *l = L->text[i];
        char mn[16];
        const char *ops;
        if (!l || z51_is_comment(l) || !z51_split_insn(l, mn, sizeof mn, &ops)) {
            continue; /* (labels too: the code goes on) */
        }
        if (++steps > 40) {
            return false; /* (instructions: comments and labels do not count) */
        }
        char o[96];
        snprintf(o, sizeof o, "%s", ops);
        for (char *q = o; *q; q++) {
            *q = (char)z51_lower(*q);
        }
        if (!strcmp(mn, "ld") && !strncmp(o, "hl,", 3)) {
            return true;
        }
        if (!strcmp(mn, "ld") && (o[0] == 'h' || o[0] == 'l') &&
            o[1] == ',') { /* LD H,x / LD L,x */
            if (z51_ops_mention_hl(o + 2)) {
                return false;
            }
            written |= o[0] == 'h' ? 1 : 2;
            if (written == 3) {
                return true;
            }
            continue;
        }
        if (!strcmp(mn, "pop") && !strncmp(o, "hl", 2)) {
            return true;
        }
        if (!strcmp(mn, "ret") && L->ret_aware && !ret_reads_hl(L, i)) {
            if (!o[0] || o[0] == ';') {
                return true; /* the function's result is not in HL */
            }
            continue; /* RET cc: HL dead that way; on otherwise */
        }
        char callee[96];
        size_t tn = strcspn(ops, " \t;");
        snprintf(callee, sizeof callee, "%.*s", (int)tn, ops); /* (a label: its case) */
        if (!strcmp(mn, "call") && !strchr(callee, ',') && !call_reads_hl(L->r, callee)) {
            return true; /* (written: the caller does not count on it after) */
        }
        if (!strcmp(mn, "call") || !strcmp(mn, "ret") || !strcmp(mn, "rst") ||
            !strcmp(mn, "reti") || !strcmp(mn, "retn")) {
            return false;
        }
        if (!strcmp(mn, "jr") || !strcmp(mn, "jp") || !strcmp(mn, "djnz")) {
            if (o[0] == '(') {
                return false;
            }
            const char *comma = strchr(o, ',');
            bool cond = (comma && (comma - o) <= 2) || !strcmp(mn, "djnz");
            const char *t = comma && (comma - o) <= 2 ? comma + 1 : o;
            int to = z51_find_label_line(L, t);
            if (to < 0) {
                return false;
            }
            if (seen_label(sn, to)) { /* gone through already */
                if (!cond) {
                    return true;
                }
                continue;
            }
            if (!cond) {
                i = to;
                continue;
            }
            if (!hl_dead_rec(L, to + 1, depth + 1, sn)) {
                return false;
            }
            continue;
        }
        if (z51_ops_mention_hl(o) || !strcmp(mn, "ex") ||
            (z51_line_regs(l, NULL, 0) & (Z51_RG_H | Z51_RG_L))) {
            return false;   /* (the block instructions, OTIR's too, and EXX) */
        }
    }
    return false;
}

/* are the registers of `mask` (Z51_RG_B, _C, _D, _E) never read from line i on, along the code
 * (both ways of a jump), each written before it is read? A call, a return: they may be read */
static bool regs_dead_rec(Z51Lines *L, int i, int depth, seen_t *sn, int mask);
bool z51_regs_dead_from(Z51Lines *L, int i, int mask)
{
    seen_t sn = { { 0 }, 0 };
    return regs_dead_rec(L, i, 0, &sn, mask);
}

bool z51_b_dead_from(Z51Lines *L, int i, int depth)
{
    seen_t sn = { { 0 }, 0 };
    return regs_dead_rec(L, i, depth, &sn, Z51_RG_B);
}

static bool regs_dead_rec(Z51Lines *L, int i, int depth, seen_t *sn, int mask)
{
    static const struct {
        char name;
        int bit;
    } one[] = { { 'b', Z51_RG_B }, { 'c', Z51_RG_C }, { 'd', Z51_RG_D }, { 'e', Z51_RG_E } };
    if (depth > 6) {
        return false;
    }
    for (int steps = 0; i >= 0 && i < L->n; i++) {
        const char *l = L->text[i];
        char mn[16];
        const char *ops;
        if (!l || z51_is_comment(l) || !z51_split_insn(l, mn, sizeof mn, &ops)) {
            continue; /* (labels too: the code goes on) */
        }
        if (++steps > 64) {
            return false; /* (instructions: comments and labels do not count) */
        }
        char o[96];
        snprintf(o, sizeof o, "%s", ops);
        for (char *q = o; *q; q++) {
            *q = (char)z51_lower(*q);
        }
        char *semi = strchr(o, ';');
        if (semi) {
            *semi = 0;
        }
        int whole = (!strncmp(o, "bc", 2) ? Z51_RG_B | Z51_RG_C : 0) |
                    (!strncmp(o, "de", 2) ? Z51_RG_D | Z51_RG_E : 0);
        if (whole && (o[2] == ',' || !o[2]) &&
            ((!strcmp(mn, "ld") && o[2] == ',') || !strcmp(mn, "pop"))) {
            char src[104];
            snprintf(src, sizeof src, "\tld a,%s", o[2] ? o + 3 : "0");
            if (!strcmp(mn, "pop") || !(z51_line_regs(src, NULL, 0) & mask)) {
                mask &= ~whole; /* written whole, its value not read */
                if (!mask) {
                    return true;
                }
                continue;
            }
        }
        for (int k = 0; k < 4; k++) {
            if (!strcmp(mn, "ld") && o[0] == one[k].name && o[1] == ',' && (mask & one[k].bit)) {
                char src[104];
                snprintf(src, sizeof src, "\tld a,%s", o + 2); /* (what its source reads) */
                if (z51_line_regs(src, NULL, 0) & mask) {
                    return false;
                }
                mask &= ~one[k].bit;
                if (!mask) {
                    return true;
                }
                goto next;
            }
        }
        if (!strcmp(mn, "ex") && !strcmp(o, "de,hl") && (mask & (Z51_RG_D | Z51_RG_E))) {
            /* DE's value goes to HL: dead there, it is dead; DE now holds HL's */
            if (!z51_hl_dead_from(L, i + 1, depth + 1)) {
                return false;
            }
            mask &= ~(Z51_RG_D | Z51_RG_E);
            if (!mask) {
                return true;
            }
            continue;
        }
        if (!strcmp(mn, "ret") && !ret_reads(L, i, mask)) {
            if (!o[0]) {
                return true; /* the function's result is not there */
            }
            continue; /* RET cc: dead that way; on otherwise */
        }
        if (!strcmp(mn, "call") || !strcmp(mn, "ret") || !strcmp(mn, "rst") ||
            !strcmp(mn, "reti") || !strcmp(mn, "retn") ||
            (!strcmp(mn, "djnz") && (mask & Z51_RG_B))) {
            return false;
        }
        if (!strcmp(mn, "jr") || !strcmp(mn, "jp") || !strcmp(mn, "djnz")) {
            if (o[0] == '(') {
                return false;
            }
            const char *comma = strchr(o, ',');
            bool cond = (comma && (comma - o) <= 2) || !strcmp(mn, "djnz");
            const char *t = comma && (comma - o) <= 2 ? comma + 1 : o;
            int to = z51_find_label_line(L, t);
            if (to < 0) {
                return false;
            }
            if (seen_label(sn, to * 16 + mask)) { /* gone through with these */
                if (!cond) {
                    return true;
                }
                continue;
            }
            if (!cond) {
                i = to;
                continue;
            }
            if (!regs_dead_rec(L, to + 1, depth + 1, sn, mask)) {
                return false;
            }
            continue;
        }
        if (z51_line_regs(l, NULL, 0) & mask) {
            return false;
        }
    next:;
    }
    return false;
}

/* an instruction on (HL) as one on (IX+k): its text, and its cost there more than on (HL); false if
 * none */
static bool ix_form(const char *l, int k, char *out, size_t n, int *extra)
{
    char mn[16];
    const char *ops;
    if (!l || l[0] != '\t' || !z51_split_insn(l, mn, sizeof mn, &ops) || k < 0 || k > 126) {
        return false;
    }
    const char *h = strstr(ops, "(hl)");
    if (!h) {
        return false;
    }
    static const char *const ok[] = { "ld",  "cp",  "add", "adc", "sub", "sbc", "and", "or",
                                      "xor", "inc", "dec", "rlc", "rrc", "rl",  "rr",  "sla",
                                      "sra", "srl", "bit", "set", "res", NULL };
    bool known = false;
    for (int i = 0; ok[i]; i++) {
        known |= !strcmp(mn, ok[i]);
    }
    if (!known || strstr(h + 4, "(hl)")) {
        return false;
    }
    if ((!strcmp(mn, "add") || !strcmp(mn, "adc") || !strcmp(mn, "sbc")) && strncmp(ops, "a,", 2)) {
        return false;
    }
    snprintf(out, n, "\t%s %.*s(ix+%d)%s", mn, (int)(h - ops), ops, k, h + 4);
    *extra = !strcmp(mn, "ld") && strstr(ops, "),") && !strstr(ops, "),a") && !strstr(ops, "),b") &&
                     !strstr(ops, "),c") && !strstr(ops, "),d") && !strstr(ops, "),e") &&
                     !strstr(ops, "),h") && !strstr(ops, "),l")
                 ? 9   /* ld (hl),n */
                 : 12; /* the rest: 7 -> 19, 11 -> 23, 15 -> 23 */
    return true;
}

/* an LD HL,(p) at line i: its offset and the (HL) instructions after it, while HL keeps the
 * address; what it saves as (IX+d), or false when HL is still needed after */
static bool ix_access(Z51Lines *L, int i, int limit, int *gain, int *end)
{
    int j = z51_next_line(L, i), k = 0, g = 16; /* LD HL,(p) goes */
    if (j >= 0 && j < limit && L->text[j] && !strncmp(L->text[j], "\tld de,", 7)) {
        int jj = z51_next_line(L, j), v, used = 0;
        if (jj >= 0 && jj < limit && !strcmp(L->text[jj], "\tadd hl,de") &&
            sscanf(L->text[j] + 7, "%d%n", &v, &used) == 1 && !L->text[j][7 + used]) {
            k = v, g += 21, j = z51_next_line(L, jj);
        }
    }
    bool any = false;
    for (int steps = 0; j >= 0 && j < limit && steps < 40; steps++) {
        const char *l = L->text[j];
        char tmp[200];
        int extra;
        if (!strcmp(l, "\tinc hl")) {
            k++, g += 6, j = z51_next_line(L, j);
            continue;
        }
        if (!strcmp(l, "\tdec hl")) {
            k--, g += 6, j = z51_next_line(L, j);
            continue;
        }
        if (ix_form(l, k, tmp, sizeof tmp, &extra)) {
            g -= extra;
            any = true;
            bool writes_h = !strncmp(l, "\tld h,", 6), writes_l = !strncmp(l, "\tld l,", 6);
            if (writes_h ||
                writes_l) { /* a word read: LD H,(HL) / LD L,A ends it, HL the value now */
                int nx = z51_next_line(L, j);
                if (nx < 0 || nx >= limit) {
                    return false;
                }
                const char *x = L->text[nx];
                if (writes_h && !strncmp(x, "\tld l,", 6) && !strstr(x, "(hl)") && x[6] != 'h' &&
                    x[6] != 'l') {
                    *gain = g, *end = nx;
                    return any;
                }
                return false;
            }
            j = z51_next_line(L, j);
            continue;
        }
        char mn[16];
        const char *ops;
        if (z51_is_label(l)) { /* the code goes on into a label: HL must not be needed from there */
            if (!z51_hl_dead_from(L, j, 0)) {
                return false;
            }
            *gain = g, *end = j - 1;
            return any;
        }
        if (!z51_split_insn(l, mn, sizeof mn, &ops)) {
            return false;
        }
        char o[96];
        snprintf(o, sizeof o, "%s", ops);
        for (char *q = o; *q; q++) {
            *q = (char)z51_lower(*q);
        }
        bool jump = !strcmp(mn, "jr") || !strcmp(mn, "jp");
        const char *comma = strchr(o, ',');
        if (jump && comma && comma - o <= 2 &&
            o[0] != '(') { /* a conditional jump: HL not needed there */
            int to = z51_find_label_line(L, comma + 1);
            if (to < 0 || !z51_hl_dead_from(L, to + 1, 0)) {
                return false;
            }
            j = z51_next_line(L, j);
            continue;
        }
        static const char *const block[] = { "ldir", "lddr", "ldi", "ldd", "cpir", "cpdr",
                                             "cpi",  "cpd",  "ex",  "exx", NULL };
        bool blk = false;
        for (int q = 0; block[q]; q++) {
            blk |= !strcmp(mn, block[q]);
        }
        if (!jump && !blk && strcmp(mn, "call") && strcmp(mn, "ret") && strcmp(mn, "djnz") &&
            strcmp(mn, "rst") && !z51_ops_mention_hl(o)) {
            j = z51_next_line(L, j); /* leaves HL alone */
            continue;
        }
        /* anything else ends it: HL must not be needed from here */
        if (!z51_hl_dead_from(L, j, 0)) {
            return false;
        }
        *gain = g, *end = j - 1;
        return any;
    }
    return false;
}

/* does routine c call routine k, maybe through others? */
static bool calls_into(const Z51Routines *R, int c, int k, char *seen)
{
    if (seen[c]) {
        return false;
    }
    seen[c] = 1;
    for (int q = 0; q < R->ncalls[c]; q++) {
        if (R->calls[c][q] == k || calls_into(R, R->calls[c][q], k, seen)) {
            return true;
        }
    }
    return false;
}

/* a word local the code uses as an address, in IX (lines from..to of routine k): its uses (us),
 * where it lives (lo..hi, over the loops it crosses), what that saves, weighed by the loops (gain);
 * false when it cannot: another form of use, or IX not free there (its code and what it calls) */
/* IXH or IXL (bits 1, 2) read before written from line i on, following the jumps: a local kept
 * there is still needed (unknown flow: it is). `seen`: for each label, the halves already followed
 * from it (each half is independent, so a half followed once needs no second walk) */
static bool ix_half_live_from(Z51Lines *L, int i, int what, uint8_t *seen)
{
    for (; i >= 0 && i < L->n && what; i++) {
        char mn[16];
        const char *ops;
        if (!L->text[i] || !z51_split_insn(L->text[i], mn, sizeof mn, &ops)) {
            continue;
        }
        bool hx = false, lx = false, whole = false; /* the operands' words, exactly */
        for (const char *q = ops; *q && *q != ';';) {
            size_t n = 0;
            while (q[n] &&
                   (isalnum((unsigned char)q[n]) || q[n] == '_' || q[n] == '.' || q[n] == '@')) {
                n++;
            }
            if (!n) {
                q++;
                continue;
            }
            char w[8] = "";
            if (n < sizeof w) {
                for (size_t k = 0; k < n; k++) {
                    w[k] = (char)z51_lower(q[k]);
                }
                w[n] = 0;
            }
            hx |= !strcmp(w, "ixh") || !strcmp(w, "xh") || !strcmp(w, "hx");
            lx |= !strcmp(w, "ixl") || !strcmp(w, "xl") || !strcmp(w, "lx");
            whole |= !strcmp(w, "ix"); /* IX as a pair, (ix+d) */
            q += n;
        }
        int mentioned = (hx ? 1 : 0) | (lx ? 2 : 0) | (whole ? 3 : 0);
        /* written only: LD IXH,x / LD IXL,x (x not itself), LD IX,nn, POP IX */
        int written = 0;
        if (!strcmp(mn, "ld") && (!strncmp(ops, "ixh,", 4) || !strncmp(ops, "ixl,", 4)) &&
            !strstr(ops + 4, "ix")) {
            written = ops[2] == 'h' ? 1 : 2;
        } else if ((!strcmp(mn, "ld") && !strncmp(ops, "ix,", 3) && !strchr(ops, '(')) ||
                   (!strcmp(mn, "pop") && !strncmp(ops, "ix", 2))) {
            written = 3;
        }
        if (mentioned & what & ~written) {
            return true;
        }
        what &= ~written;
        if (!what) {
            return false;
        }
        if (!strcmp(mn, "ret") || !strcmp(mn, "reti") || !strcmp(mn, "retn")) {
            if (!*ops || *ops == ';') {
                return false; /* the function's locals end */
            }
            continue;
        }
        bool cond = !strcmp(mn, "djnz") ||
                    ((!strcmp(mn, "jr") || !strcmp(mn, "jp")) && strchr(ops, ',') && ops[0] != '(');
        if (!strcmp(mn, "jp") && ops[0] == '(') {
            return true;
        }
        if (!strcmp(mn, "jr") || !strcmp(mn, "jp") || !strcmp(mn, "djnz")) {
            const char *target = cond && strcmp(mn, "djnz") ? strchr(ops, ',') + 1 : ops;
            char name[200];
            size_t n = strcspn(target, " \t;");
            snprintf(name, sizeof name, "%.*s", (int)n, target);
            int to = z51_find_label_line(L, name);
            if (to < 0) {
                return true;
            }
            int fresh = what & ~seen[to];
            seen[to] |= (uint8_t)what;
            if (!fresh) { /* followed from there already */
                if (!cond) {
                    return false;
                }
                continue;
            }
            if (!cond) {
                i = to, what = fresh;
                continue;
            }
            if (ix_half_live_from(L, to + 1, fresh, seen)) {
                return true;
            }
        }
    }
    return what != 0;
}

static bool ix_half_live(Z51Lines *L, int i, int what)
{
    uint8_t *seen = core_alloc_zero((size_t)(L->n ? L->n : 1));
    bool live = ix_half_live_from(L, i, what, seen);
    core_free(seen);
    return live;
}

bool z51_ix_plan(Z51Lines *L, const bool *own, const Z51Routines *RT, int k, int (*loops)[2],
                 int nloops, const int *depth, const Z51Sym *s, Z51IxUse *us, int *nu, int *lo,
                 int *hi, long *gain)
{
    int from = RT->rs[k].from, to = RT->rs[k].to;
    *nu = 0, *lo = *hi = -1, *gain = 0;
    for (int i = 0; i < L->n; i++) {
        const char *l = L->text[i];
        if (!l || z51_is_comment(l) || !z51_find_name(l, s->label)) {
            continue;
        }
        if (i < from || i >= to) {
            if (l[0] == '\t' || !strstr(l, "equ")) {
                return false;
            }
            continue;
        }
        if (own[i] || *nu == 128) {
            return false;
        }
        char ld[320], st[320];
        snprintf(ld, sizeof ld, "\tld hl,(%s)", s->label);
        snprintf(st, sizeof st, "\tld (%s),hl", s->label);
        if (!strcmp(l, st)) {
            us[(*nu)++] = (Z51IxUse){ i, true, false, -5, i };
        } else if (!strcmp(l, ld)) {
            int g = 0, end = i;
            bool acc = ix_access(L, i, to, &g, &end);
            us[(*nu)++] = (Z51IxUse){ i, false, acc, acc ? g : -9, acc ? end : i };
        } else {
            return false;
        }
        if (*lo < 0) {
            *lo = i;
        }
        *hi = us[*nu - 1].end > i ? us[*nu - 1].end : i;
    }
    if (!*nu) {
        return false;
    }
    int first = *lo;                /* (its first line, where it may be written whole) */
    for (bool more = true; more;) { /* the loops it lives across: all of them */
        more = false;
        for (int q = 0; q < nloops; q++) {
            if (loops[q][0] <= *hi && loops[q][1] >= *lo &&
                (loops[q][0] < *lo || loops[q][1] > *hi)) {
                if (*lo == first && loops[q][0] < *lo && loops[q][1] >= *hi &&
                    z51_dead_at_head(L, loops[q][0], loops[q][1], *lo, s->label, true)) {
                    continue; /* written at each turn before it is read: nothing goes round */
                }
                if (loops[q][0] < *lo) {
                    *lo = loops[q][0];
                }
                if (loops[q][1] > *hi) {
                    *hi = loops[q][1];
                }
                more = true;
            }
        }
    }
    int busy = 0;
    for (int i = *lo; i <= *hi; i++) {
        char t[300];
        if (L->text[i] && !z51_is_comment(L->text[i]) && z51_find_name(L->text[i], s->label)) {
            continue;
        }
        busy |= z51_line_regs(L->text[i], t, sizeof t);
        char mn[16];
        const char *ops;
        if (t[0] && L->text[i] && z51_split_insn(L->text[i], mn, sizeof mn, &ops) &&
            !strcmp(mn, "call")) {
            int c = z51_routine_of(RT->rs, RT->n, t);
            busy |= c < 0 ? Z51_RG_ALL : RT->rs[c].clob;
        }
    }
    if (busy & (Z51_RG_IXH | Z51_RG_IXL) || ix_half_live(L, *hi + 1, 3)) {
        return false;
    }
    for (int u = 0; u < *nu; u++) {
        long w = 1;
        for (int q = 0; q < depth[us[u].line - from] && w < 1 << 24; q++) {
            w *= 8;
        }
        *gain += w * us[u].gain;
    }
    return true;
}

void z51_ix_pass(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    Z51Routines RT = z51_scan_routines(r, &L);
    for (int k = 0; k < RT.n; k++) {
        Z51Fn *f = RT.rs[k].f;
        if (!f || f->recursive || f->interrupt || f->is_asm) {
            continue;
        }
        /* a function calling this one (maybe through others) may keep a local in IXH / IXL across
         * the call */
        bool caller_ix = false;
        for (int c = 0; c < RT.n && !caller_ix; c++) {
            if (c == k || !(RT.rs[c].own & (Z51_RG_IXH | Z51_RG_IXL))) {
                continue;
            }
            char *seen = core_alloc_zero((size_t)RT.n);
            caller_ix = calls_into(&RT, c, k, seen);
            core_free(seen);
        }
        /* then it keeps IX for them: PUSH IX at its start, POP IX before each RET (29 T-states a
         * call); not with a RET cc or another way out */
        int from = RT.rs[k].from, to = RT.rs[k].to;
        if (caller_ix) {
            bool plain = true;
            for (int i = from; i < to && plain; i++) {
                char mn[16];
                const char *ops;
                if (!L.text[i] || !z51_split_insn(L.text[i], mn, sizeof mn, &ops)) {
                    continue;
                }
                if (!strcmp(mn, "ret") && *ops && *ops != ';') {
                    plain = false;
                }
                if (!strcmp(mn, "reti") || !strcmp(mn, "retn") ||
                    (!strcmp(mn, "jp") && ops[0] == '(')) {
                    plain = false;
                }
            }
            if (!plain) {
                continue;
            }
        }
        int span = to - from;
        int *depth = core_alloc_zero((size_t)(span ? span : 1) * sizeof(int));
        int (*loops)[2] = core_alloc(sizeof(int[2]) * (size_t)(span ? span : 1));
        int nloops = 0;
        for (int i = from; i < to; i++) {
            char t[300];
            z51_line_regs(L.text[i], t, sizeof t);
            if (!t[0]) {
                continue;
            }
            for (int j = from; j < i; j++) {
                char name[300];
                if (L.text[j] && z51_label_name(L.text[j], name, sizeof name) && !strcmp(name, t)) {
                    for (int q = j; q <= i; q++) {
                        depth[q - from]++;
                    }
                    loops[nloops][0] = j, loops[nloops][1] = i, nloops++;
                    break;
                }
            }
        }
        for (int v = 0; v < f->nlocals; v++) {
            Z51Sym *s = f->locals[v];
            if (!s->label || s->reg || z51_size_of(r, s->type) != 2 || z51_is_agg(r, s->type)) {
                continue;
            }
            Z51IxUse us[128];
            int nu = 0, lo = -1, hi = -1;
            long gain = 0;
            if (!z51_ix_plan(&L, own, &RT, k, loops, nloops, depth, s, us, &nu, &lo, &hi, &gain)) {
                continue;
            }
            if (caller_ix) {
                gain -= 29;
            }
            if (gain <= 0) {
                continue;
            }
            /* rewrite: stores, plain loads, accesses (from the last: the lines' places stay) */
            for (int u = nu - 1; u >= 0; u--) {
                int i = us[u].line;
                if (us[u].store) {
                    core_free(L.text[i]);
                    L.text[i] = core_str_dup("\tpush hl\n\tpop ix");
                    continue;
                }
                if (!us[u].ok) {
                    core_free(L.text[i]);
                    L.text[i] = core_str_dup("\tpush ix\n\tpop hl");
                    continue;
                }
                int kk = 0, j = z51_next_line(&L, i);
                z51_drop(&L, i);
                if (j >= 0 && !strncmp(L.text[j], "\tld de,", 7)) {
                    int jj = z51_next_line(&L, j), step;
                    if (jj >= 0 && !strcmp(L.text[jj], "\tadd hl,de") &&
                        sscanf(L.text[j] + 7, "%d", &step) == 1) {
                        kk = step;
                        z51_drop(&L, j), z51_drop(&L, jj);
                        j = z51_next_line(&L, jj);
                    }
                }
                for (; j >= 0 && j <= us[u].end; j = z51_next_line(&L, j)) {
                    char tmp[200];
                    int extra;
                    if (!strcmp(L.text[j], "\tinc hl")) {
                        kk++, z51_drop(&L, j);
                        continue;
                    }
                    if (!strcmp(L.text[j], "\tdec hl")) {
                        kk--, z51_drop(&L, j);
                        continue;
                    }
                    if (ix_form(L.text[j], kk, tmp, sizeof tmp, &extra)) {
                        core_free(L.text[j]);
                        L.text[j] = core_str_dup(tmp);
                    }
                }
            }
            s->reg = 9;      /* IX */
            if (caller_ix) { /* IX kept for the callers */
                int first = from;
                while (first < to && !L.text[first]) {
                    first++;
                }
                char *t = z51_strf(r, "\tpush ix\n%s", L.text[first]);
                core_free(L.text[first]);
                L.text[first] = core_str_dup(t);
                for (int i = from; i < to; i++) {
                    if (L.text[i] && !strcmp(L.text[i], "\tret")) {
                        core_free(L.text[i]);
                        L.text[i] = core_str_dup("\tpop ix\n\tret");
                    }
                }
            }
            break; /* one per function: IX is one */
        }
        core_free(depth), core_free(loops);
    }
    z51_free_routines(&RT);
    core_free(own);
    z51_join_out(r, &L);
}
