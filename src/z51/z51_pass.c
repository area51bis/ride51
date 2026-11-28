/*
 * z51/z51_pass.c - The passes over the assembly: lines, peephole, relaxing jumps, assembling.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"
#include "core/str.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- a pass over the assembly */

Z51Lines z51_split_out(Z51 *r)
{
    Z51Lines L = { core_alloc(sizeof(char *) * (size_t)(r->nmap + 1)),
                   core_alloc(sizeof(Z51SourcePos) * (size_t)(r->nmap + 1)), 0, r, false };
    char *p = r->out;
    for (int i = 0; i < r->nmap && p && *p; i++) {
        char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        L.text[L.n] = core_alloc(n + 1);
        memcpy(L.text[L.n], p, n);
        L.text[L.n][n] = 0;
        L.map[L.n++] = r->map[i];
        p = e ? e + 1 : NULL;
    }
    return L;
}

void z51_join_out(Z51 *r, Z51Lines *L)
{
    r->outlen = 0, r->nmap = 0;
    if (r->out) {
        r->out[0] = 0;
    }
    for (int i = 0; i < L->n; i++) {
        if (L->text[i]) { /* (a pass may have put several instructions in one: each its own line) */
            r->at = L->map[i];
            for (char *p = L->text[i];;) {
                char *nl = strchr(p, '\n');
                if (nl) {
                    *nl = 0;
                }
                z51_out_line(r, p);
                if (!nl) {
                    break;
                }
                p = nl + 1;
            }
        }
        core_free(L->text[i]);
    }
    core_free(L->text), core_free(L->map);
}

bool z51_is_comment(const char *l)
{
    return l[0] == ';' || !l[0];
}

/* which lines are the program's own assembly (between ASM_BEGIN and ASM_END): the passes leave them
 */
bool *z51_lines_of_asm(Z51Lines *L)
{
    bool *m = core_alloc_zero((size_t)(L->n ? L->n : 1) * sizeof *m);
    bool in = false;
    for (int i = 0; i < L->n; i++) {
        if (L->text[i] && !strcmp(L->text[i], ";@asm")) {
            in = true;
        } else if (L->text[i] && !strcmp(L->text[i], ";@end asm")) {
            in = false;
        }
        m[i] = in;
    }
    return m;
}
bool z51_is_label(const char *l)
{
    return l[0] && l[0] != '\t' && l[0] != ';' && l[0] != ' ';
}

/* the next line that is code or a label (comments and empty lines skipped), -1 none */
int z51_next_line(Z51Lines *L, int i)
{
    for (i++; i < L->n; i++) {
        if (L->text[i] && !z51_is_comment(L->text[i])) {
            return i;
        }
    }
    return -1;
}

void z51_drop(Z51Lines *L, int i)
{
    core_free(L->text[i]);
    L->text[i] = NULL;
}

/* the bit insn_changes gives for a register of A B C D E H L */
static int hv_bit(char r)
{
    return r == 'a'               ? 1 << Z51_HV_A
           : r == 'b' || r == 'c' ? 1 << Z51_HV_BC
           : r == 'd' || r == 'e' ? 1 << Z51_HV_DE
                                  : 1 << Z51_HV_HL;
}

/* after LD x,y: the same copy, or the one back (LD y,x), further on along straight code (from line
 * j) with x and y unchanged there (the compiler's lines or an asm { }'s), -1 none */
static int copy_again(Z51Lines *L, const bool *own, int j, char x, char y)
{
    int regs = hv_bit(x) | hv_bit(y);
    char same[8], back[8];
    snprintf(same, sizeof same, "\tld %c,%c", x, y);
    snprintf(back, sizeof back, "\tld %c,%c", y, x);
    for (int steps = 0; j >= 0 && steps < 64; j = z51_next_line(L, j), steps++) {
        const char *l = L->text[j];
        if (z51_is_label(l)) {
            return -1;
        }
        if (!own[j] && (!strcmp(l, same) || !strcmp(l, back))) {
            return j;
        }
        char t[300], lt[300];
        if (own[j] && !z51_plain_asm(l, t, lt, sizeof t)) {
            return -1;
        }
        const char *q = own[j] ? lt : l;
        if (!strcmp(q, same) || !strcmp(q, back)) {
            continue; /* (an asm's own: they stay equal) */
        }
        char mn[16];
        const char *ops;
        if (!z51_split_insn(q, mn, sizeof mn, &ops)) {
            return -1;
        }
        if (!strcmp(mn, "jp") || !strcmp(mn, "jr") || !strcmp(mn, "djnz") || !strcmp(mn, "call") ||
            !strcmp(mn, "ret") || !strcmp(mn, "reti") || !strcmp(mn, "retn") ||
            !strcmp(mn, "rst") || !strcmp(mn, "halt")) {
            return -1;
        }
        int ch = z51_insn_changes(q);
        if (ch < 0 || ch & regs) {
            return -1;
        }
    }
    return -1;
}

/* LD x,r taken out (line k) where the range of r's variable ended (;@end live just after it): the
 * next instruction goes in its place, before the marks, when it leaves r alone, so the debugger
 * still finds the variable at the start of the line that used it last */
static void live_on(Z51Lines *L, const bool *own, int k, char r)
{
    int m = k + 1;
    while (m < L->n && (!L->text[m] || !strncmp(L->text[m], ";@end live ", 11))) {
        m++;
    }
    if (m == k + 1 || m >= L->n || z51_is_comment(L->text[m]) || z51_is_label(L->text[m]) ||
        own[m]) {
        return;
    }
    int ch = z51_insn_changes(L->text[m]);
    if (ch < 0 || ch & hv_bit(r)) {
        return;
    }
    L->text[k] = L->text[m], L->map[k] = L->map[m], L->text[m] = NULL;
}

/* ---- where names are named ---- */

struct Z51NameRef {
    const char *name; /* in the index's names */
    size_t len;
    int line;
};

static bool name_char(char c)
{
    return z51_ident_char(c) || c == '.' || c == '@';
}

static int by_name_line(const void *a, const void *b)
{
    const struct Z51NameRef *x = a, *y = b;
    int c = memcmp(x->name, y->name, x->len < y->len ? x->len : y->len);
    if (c == 0 && x->len != y->len) {
        c = x->len < y->len ? -1 : 1;
    }
    return c != 0 ? c : (x->line > y->line) - (x->line < y->line);
}

Z51NameIndex z51_name_index(const Z51Lines *L)
{
    Z51NameIndex x = { NULL, 0, NULL };
    int cap = 0;
    size_t size = 0, used = 0;
    for (int i = 0; i < L->n; i++) {
        size += L->text[i] ? strlen(L->text[i]) : 0;
    }
    x.names = core_alloc(size ? size : 1);
    for (int i = 0; i < L->n; i++) {
        const char *l = L->text[i];
        if (!l || z51_is_comment(l)) {
            continue;
        }
        for (const char *p = l; *p;) {
            if (!name_char(*p)) {
                p++;
                continue;
            }
            const char *s = p;
            while (name_char(*p)) {
                p++;
            }
            x.refs = z51_grow(x.refs, &cap, x.n + 1, sizeof *x.refs);
            memcpy(x.names + used, s, (size_t)(p - s));
            x.refs[x.n++] = (struct Z51NameRef){ x.names + used, (size_t)(p - s), i };
            used += (size_t)(p - s);
        }
    }
    qsort(x.refs, (size_t)x.n, sizeof *x.refs, by_name_line);
    int kept = 0; /* a line that names a name twice: once */
    for (int i = 0; i < x.n; i++) {
        if (kept == 0 || by_name_line(&x.refs[kept - 1], &x.refs[i]) != 0) {
            x.refs[kept++] = x.refs[i];
        }
    }
    x.n = kept;
    return x;
}

void z51_name_index_free(Z51NameIndex *x)
{
    core_free(x->refs);
    core_free(x->names);
    *x = (Z51NameIndex){ NULL, 0, NULL };
}

int z51_name_lines(const Z51NameIndex *x, const char *name, int *first)
{
    size_t n = strlen(name);
    int lo = 0, hi = x->n;
    while (lo < hi) { /* the first ref not before `name` */
        int mid = (lo + hi) / 2;
        const struct Z51NameRef *m = &x->refs[mid];
        int c = memcmp(m->name, name, m->len < n ? m->len : n);
        if (c < 0 || (c == 0 && m->len < n)) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    *first = lo;
    int k = lo;
    while (k < x->n && x->refs[k].len == n && !memcmp(x->refs[k].name, name, n)) {
        k++;
    }
    return k - lo;
}

int z51_name_line(const Z51NameIndex *x, int at)
{
    return x->refs[at].line;
}

/* does a line other than `def` name this label (a jump, a table, an address)? */
bool z51_label_named(Z51Lines *L, const char *name, int def)
{
    for (int i = 0; i < L->n; i++) {
        if (i != def && L->text[i] && !z51_is_comment(L->text[i]) &&
            z51_find_name(L->text[i], name)) {
            return true;
        }
    }
    return false;
}

/* small, sure things: a value read back just after it was written, a push undone at once, a jump
 * to the next line, OR A after AND */
void z51_peephole(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    for (bool more = true; more;) {
        more = false;
        for (int i = 0; i < L.n; i++) {
            char *a = L.text[i];
            if (!a || z51_is_comment(a) || z51_is_label(a) || own[i]) {
                continue;
            }
            int j = z51_next_line(&L, i);
            if (j < 0) {
                break;
            }
            char rx[8], ry[8];
            int used = 0; /* (sscanf counts the address even when the rest of the line differs) */
            if (sscanf(a, "\tld %7[a-z],%7[a-z]%n", rx, ry, &used) == 2 && !a[used] &&
                strlen(rx) == 1 && strlen(ry) == 1 && strchr("abcdehl", rx[0]) &&
                strchr("abcdehl", ry[0]) && rx[0] != ry[0]) {
                int k = copy_again(&L, own, j, rx[0], ry[0]);
                if (k >= 0) { /* ld b,a / ... / ld a,b (or ld b,a again) */
                    char read = L.text[k][4] == rx[0] ? ry[0] : rx[0];
                    z51_drop(&L, k), more = true;
                    live_on(&L, own, k, read);
                    continue;
                }
            }
            /* after RET / JP / JR (unconditional): instructions no jump reaches, and the compiler's
             * own labels (fn.@n) nothing names, go; not data (a when's table), not asm, not the
             * other labels */
            if (!strcmp(a, "\tret") || !strcmp(a, "\treti") || !strcmp(a, "\tretn") ||
                !strcmp(a, "\tjp (hl)") ||
                ((!strncmp(a, "\tjp ", 4) || !strncmp(a, "\tjr ", 4)) && !strchr(a, ','))) {
                bool gone = false;
                for (int q = j; q >= 0 && !own[q]; q = z51_next_line(&L, q)) {
                    const char *t = L.text[q];
                    char name[300], mn[16];
                    const char *ops;
                    if (z51_is_label(t)) {
                        const char *at =
                            z51_label_name(t, name, sizeof name) ? strstr(name, ".@") : NULL;
                        bool numeric =
                            at && at[2] && strspn(at + 2, "0123456789") == strlen(at + 2);
                        if (!numeric || z51_label_named(&L, name, q)) {
                            break;
                        }
                    } else if (!z51_split_insn(t, mn, sizeof mn, &ops)) {
                        break;
                    }
                    z51_drop(&L, q), gone = true;
                }
                if (gone) {
                    more = true;
                    continue;
                }
            }
            if (own[j]) {
                continue;
            }
            char *b = L.text[j];
            /* LD H,x / LD L,y read only by LD A,H / LD A,L (x, y unchanged), HL not needed after:
             * those read x, y */
            char hx[8], ly[8];
            int u3 = 0, u4 = 0;
            if (sscanf(a, "\tld h,%7[a-z]%n", hx, &u3) == 1 && !a[u3] &&
                sscanf(b, "\tld l,%7[a-z]%n", ly, &u4) == 1 && !b[u4] && strlen(hx) == 1 &&
                strlen(ly) == 1 && strchr("bcde", hx[0]) && strchr("bcde", ly[0])) {
                int keep = hv_bit(hx[0]) | hv_bit(ly[0]), reads[8], nr = 0,
                    q = z51_next_line(&L, j);
                for (; q >= 0 && !own[q] && nr < 8; q = z51_next_line(&L, q)) {
                    const char *t = L.text[q];
                    if (!strcmp(t, "\tld a,h") || !strcmp(t, "\tld a,l")) {
                        reads[nr++] = q;
                        continue;
                    }
                    char mn[16];
                    const char *ops;
                    if (z51_is_label(t) || !z51_split_insn(t, mn, sizeof mn, &ops) ||
                        !strcmp(mn, "jp") || !strcmp(mn, "jr") || !strcmp(mn, "djnz") ||
                        !strcmp(mn, "call") || !strcmp(mn, "ret") || z51_ops_mention_hl(ops)) {
                        break;
                    }
                    int ch = z51_insn_changes(t);
                    if (ch < 0 || ch & keep) {
                        break;
                    }
                }
                if (nr && q >= 0 && z51_hl_dead_from(&L, q, 0)) {
                    for (int u = 0; u < nr; u++) {
                        char buf[16];
                        snprintf(buf, sizeof buf, "\tld a,%c",
                                 L.text[reads[u]][6] == 'h' ? hx[0] : ly[0]);
                        core_free(L.text[reads[u]]);
                        L.text[reads[u]] = core_str_dup(buf);
                    }
                    z51_drop(&L, i), z51_drop(&L, j), more = true;
                    continue;
                }
            }
            /* LD A,m / LD B,A / LD A,n / op B: LD A,n / op m (B not needed after) */
            if (!strcmp(b, "\tld b,a") && !strncmp(a, "\tld a,", 6)) {
                const char *m = a + 6;
                int k2 = z51_next_line(&L, j), k3 = k2 >= 0 ? z51_next_line(&L, k2) : -1;
                static const char *const ops[] = { "\tadd a,b", "\tadc a,b", "\tsub b",
                                                   "\tsbc a,b", "\tand b",   "\tor b",
                                                   "\txor b",   "\tcp b",    NULL };
                int op = -1;
                for (int u = 0; k3 >= 0 && ops[u]; u++) {
                    if (!strcmp(L.text[k3], ops[u])) {
                        op = u;
                    }
                }
                bool operand = (strlen(m) == 1 && strchr("cdehl", m[0])) || !strcmp(m, "(hl)") ||
                               !strncmp(m, "(ix", 3) || !strncmp(m, "(iy", 3) ||
                               isdigit((unsigned char)m[0]);
                if (op >= 0 && operand && !own[k2] && !own[k3] &&
                    !strncmp(L.text[k2], "\tld a,", 6) && strcmp(L.text[k2] + 6, "b") &&
                    strcmp(L.text[k2] + 6, "a") && !strchr(L.text[k2], '\n') &&
                    z51_next_line(&L, k3) >= 0 && z51_b_dead_from(&L, z51_next_line(&L, k3), 0)) {
                    char buf[160];
                    const char *opn = ops[op];
                    size_t keep = strlen(opn) - 1; /* "\tadd a," / "\tsub " ... without the b */
                    snprintf(buf, sizeof buf, "%.*s%s", (int)keep, opn, m);
                    core_free(L.text[k3]);
                    L.text[k3] = core_str_dup(buf);
                    z51_drop(&L, i), z51_drop(&L, j), more = true;
                    continue;
                }
            }
            /* PUSH IX / POP HL, INC HL / DEC HL / LD DE,n + ADD HL,DE, PUSH HL / POP IX: on IX
             * itself (HL not needed after) */
            if (!strcmp(a, "\tpush ix") && !strcmp(b, "\tpop hl")) {
                int ln[16], n = 0, q = z51_next_line(&L, j);
                bool ok = true;
                for (; q >= 0 && n < 14 && !own[q]; q = z51_next_line(&L, q)) {
                    const char *t = L.text[q];
                    if (!strcmp(t, "\tinc hl") || !strcmp(t, "\tdec hl")) {
                        ln[n++] = q;
                    } else if (!strncmp(t, "\tld de,", 7) && L.text[z51_next_line(&L, q)] &&
                               !strcmp(L.text[z51_next_line(&L, q)], "\tadd hl,de")) {
                        ln[n++] = q, q = z51_next_line(&L, q), ln[n++] = q;
                    } else {
                        break;
                    }
                }
                int p2 = q >= 0 ? z51_next_line(&L, q) : -1;
                ok = n > 0 && q >= 0 && p2 >= 0 && !own[p2] && !strcmp(L.text[q], "\tpush hl") &&
                     !strcmp(L.text[p2], "\tpop ix") && z51_next_line(&L, p2) >= 0 &&
                     z51_hl_dead_from_ret(&L, z51_next_line(&L, p2), 0);
                if (ok) {
                    for (int u = 0; u < n; u++) {
                        const char *t = L.text[ln[u]];
                        const char *to = !strcmp(t, "\tinc hl")      ? "\tinc ix"
                                         : !strcmp(t, "\tdec hl")    ? "\tdec ix"
                                         : !strcmp(t, "\tadd hl,de") ? "\tadd ix,de"
                                                                     : NULL;
                        if (to) {
                            core_free(L.text[ln[u]]), L.text[ln[u]] = core_str_dup(to);
                        }
                    }
                    z51_drop(&L, i), z51_drop(&L, j), z51_drop(&L, q), z51_drop(&L, p2),
                        more = true;
                    continue;
                }
            }
            /* LD A,x / LD A,y: the first goes (y not A itself; LD A,I and LD A,R set flags) */
            used = 0;
            int u2 = 0;
            char src1[64], src2[64];
            if (sscanf(a, "\tld a,%63s%n", src1, &used) == 1 && !a[used] && strcmp(src1, "i") &&
                strcmp(src1, "r") && sscanf(b, "\tld a,%63s%n", src2, &u2) == 1 && !b[u2] &&
                strcmp(src2, "a") && !strstr(src2, "(a")) {
                z51_drop(&L, i), more = true;
                if (strlen(src1) == 1 && strchr("bcdehl", src1[0])) {
                    live_on(&L, own, i, src1[0]);
                }
                continue;
            }
            /* PUSH x / POP y: LD y,x a byte at a time (the same bytes, 8 T-states, not 21) */
            char px[8], py[8];
            used = u2 = 0;
            if (sscanf(a, "\tpush %7[a-z]%n", px, &used) == 1 && !a[used] &&
                sscanf(b, "\tpop %7[a-z]%n", py, &u2) == 1 && !b[u2] && strcmp(px, py) &&
                strlen(px) == 2 && strlen(py) == 2 && strstr("hl de bc", px) &&
                strstr("hl de bc", py)) {
                char hi[16], lo[16];
                snprintf(hi, sizeof hi, "\tld %c,%c", py[0], px[0]);
                snprintf(lo, sizeof lo, "\tld %c,%c", py[1], px[1]);
                core_free(L.text[i]), core_free(L.text[j]);
                L.text[i] = core_str_dup(hi), L.text[j] = core_str_dup(lo), more = true;
                continue;
            }
            if (z51_is_label(b)) {
                size_t n = strlen(b);
                if (!strncmp(a, "\tjp ", 4) && n > 1 && strlen(a + 4) == n - 1 &&
                    !strncmp(a + 4, b, n - 1) && b[n - 1] == ':') {
                    z51_drop(&L, i), more = true; /* jp L / L: */
                }
                continue;
            }
            char x[300];
            if ((!strncmp(a, "\tpush ", 6) && !strncmp(b, "\tpop ", 5) && !strcmp(a + 6, b + 5))) {
                z51_drop(&L, i), z51_drop(&L, j), more = true;
                continue;
            }
            used = 0;
            if (sscanf(a, "\tld (%299[^)]),a%n", x, &used) == 1 && used && !a[used] &&
                !strncmp(b, "\tld a,(", 7) && !strncmp(b + 7, x, strlen(x)) &&
                !strcmp(b + 7 + strlen(x), ")")) {
                z51_drop(&L, j), more = true;
                continue;
            }
            used = 0;
            if (sscanf(a, "\tld (%299[^)]),hl%n", x, &used) == 1 && used && !a[used] &&
                !strncmp(b, "\tld hl,(", 8) && !strncmp(b + 8, x, strlen(x)) &&
                !strcmp(b + 8 + strlen(x), ")")) {
                z51_drop(&L, j), more = true;
                continue;
            }
            int n1, n2, u1 = 0;
            u2 = 0;
            if (sscanf(a, "\tand %d%n", &n1, &u1) == 1 && !a[u1] &&
                sscanf(b, "\tand %d%n", &n2, &u2) == 1 && !b[u2]) {
                char buf[32];
                snprintf(buf, sizeof buf, "\tand %d", n1 & n2);
                core_free(L.text[i]);
                L.text[i] = core_str_dup(buf);
                z51_drop(&L, j), more = true; /* and m / and n */
                continue;
            }
            if (!strncmp(a, "\tand ", 5) && !strcmp(b, "\tor a")) {
                z51_drop(&L, j), more = true;
                continue;
            }
        }
    }
    core_free(own);
    z51_join_out(r, &L);
}

/* the address of each line of the assembly that made bytes (-1: none) */
int32_t *z51_line_addrs(Z51 *r)
{
    int32_t *a = core_alloc(sizeof(int32_t) * (size_t)(r->nmap + 1));
    for (int i = 0; i <= r->nmap; i++) {
        a[i] = -1;
    }
    for (size_t i = 0; i < z51_asm_line_count(r->as); i++) {
        const Z51AsmLine *l = z51_asm_line_at(r->as, i);
        if (l->file == 0 && l->line >= 1 && l->line <= r->nmap) {
            a[l->line - 1] = l->address;
        }
    }
    return a;
}

/* JP to JR (and DEC B / JP NZ to DJNZ) wherever the target is near: shorter code only brings the
 * other targets nearer, so each pass keeps what the last one made */
bool z51_relax(Z51 *r)
{
    int32_t *addr = z51_line_addrs(r);
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    bool changed = false;
    for (int i = 0; i < L.n; i++) {
        char *t = L.text[i];
        if (!t || strncmp(t, "\tjp ", 4) || addr[i] < 0 || own[i]) {
            continue;
        }
        const char *op = t + 4, *target = op;
        char cc[4] = "";
        const char *comma = strchr(op, ',');
        if (comma) {
            snprintf(cc, sizeof cc, "%.*s", (int)(comma - op < 3 ? comma - op : 3), op);
            if (strcmp(cc, "nz") && strcmp(cc, "z") && strcmp(cc, "nc") && strcmp(cc, "c")) {
                continue;
            }
            target = comma + 1;
        }
        int32_t to;
        if (*target == '(' || !z51_asm_symbol(r->as, target, &to)) {
            continue;
        }
        /* dec b / jp nz,L: djnz L from the dec's address */
        int prev = i - 1;
        while (prev >= 0 && L.text[prev] && z51_is_comment(L.text[prev])) {
            prev--;
        }
        if (!strcmp(cc, "nz") && prev >= 0 && L.text[prev] && !strcmp(L.text[prev], "\tdec b") &&
            addr[prev] >= 0) {
            int32_t d = to - (addr[prev] + 2);
            if (d >= -128 && d <= 127) {
                char buf[300];
                snprintf(buf, sizeof buf, "\tdjnz %s", target);
                core_free(L.text[prev]);
                L.text[prev] = core_str_dup(buf);
                z51_drop(&L, i);
                changed = true;
                continue;
            }
        }
        int32_t d = to - (addr[i] + 2);
        if (d < -128 || d > 127) {
            continue;
        }
        char buf[300];
        snprintf(buf, sizeof buf, "\tjr %s%s%s", cc, cc[0] ? "," : "", target);
        core_free(L.text[i]);
        L.text[i] = core_str_dup(buf);
        changed = true;
    }
    core_free(addr), core_free(own);
    z51_join_out(r, &L);
    return changed;
}

/* ---------------------------------------------------------------- assembling */

void z51_assemble(Z51 *r)
{
    z51_peephole(r);
    z51_unread_pass(r);
    z51_regs_pass(r);
    z51_ix_pass(r); /* (after: where the locals took IXH / IXL, IX stays theirs) */
    z51_peephole(r);
    z51_bits_pass(r);
    z51_loads_pass(r);
    z51_hl_offset_pass(r);
    z51_unread_pass(r); /* (what loads_pass left unread) */
    z51_imm_expand(r);  /* (last: the passes leave its uses alone, D-071) */
    r->as = z51_asm_create(r->reader, r->reader_user);
    bool ok = z51_asm_assemble_text(r->as, "<z51>", r->out);
    for (int pass = 0; ok && pass < 8 && z51_relax(r);
         pass++) { /* (the messages: of the first assembly) */
        Z51Asm *again = z51_asm_create(r->reader, r->reader_user);
        if (!z51_asm_assemble_text(again, "<z51>",
                                   r->out)) { /* (cannot happen: report it as it is) */
            z51_asm_destroy(r->as);
            r->as = again;
            ok = false;
            break;
        }
        z51_asm_destroy(r->as);
        r->as = again;
    }
    if (ok) {
        z51_imm_verify(r);
    }
    bool told[8] = { false };
    for (size_t i = 0; i < z51_asm_message_count(r->as); i++) {
        const Z51AsmMessage *m = z51_asm_message_at(r->as, i);
        int bank = -1;
        for (int b = 0; b < 8 && r->banks; b++) {
            if (r->bank_to[b] && m->line > r->bank_from[b] && m->line <= r->bank_to[b]) {
                bank = b;
            }
        }
        if (bank >= 0 && strstr(m->text, "past the end of memory")) { /* a bank is 16K */
            if (!told[bank]) {
                z51_err_file(r, -1, 0, 0, "bank %d is full: its code and data pass FFFFh", bank);
            }
            told[bank] = true;
            continue;
        }
        if (strstr(m->text, "past the end of memory")) { /* the program itself: said once */
            z51_err_file(
                r, -1, 0, 0, "%s",
                r->machine == 128
                    ? "the program does not fit under FFFFh: put functions or data in bank { }"
                    : "the program does not fit in the 48K's memory: it passes FFFFh (on a "
                      "128K, functions and data can go in bank { })");
            break;
        }
        Z51SourcePos at =
            m->line > 0 && m->line <= r->nmap ? r->map[m->line - 1] : (Z51SourcePos){ -1, 0, 0 };
        if (m->file[0] && strcmp(m->file, "<z51>")) {
            at = (Z51SourcePos){ z51_load_file(r, m->file), m->line, 0 }; /* an import asm */
        }
        va_list none;
        (void)none;
        if (at.line > 0) {
            if (m->warning) {
                r->msgs = z51_grow(r->msgs, &r->capmsgs, r->nmsgs + 1, sizeof *r->msgs);
                Z51Message *w = &r->msgs[r->nmsgs++];
                w->file = r->files[at.file].path, w->line = at.line, w->col = 0, w->warning = true;
                snprintf(w->text, sizeof w->text, "%s", m->text);
            } else {
                z51_err_file(r, at.file, at.line, 0, "%s", m->text);
            }
        } else if (!m->warning) {
            z51_err_file(r, -1, 0, 0, "%s (in the compiler's assembly, line %d)", m->text, m->line);
        }
    }
    if (!ok) {
        return;
    }
    int32_t end;
    if (!r->banks && z51_asm_symbol(r->as, "@common.end",
                                    &end)) { /* the stack: what is left above the program */
        int32_t top = r->rom ? 0xFF58 : 0x10000, room = top - end;
        if (room < 256) {
            r->msgs = z51_grow(r->msgs, &r->capmsgs, r->nmsgs + 1, sizeof *r->msgs);
            Z51Message *w = &r->msgs[r->nmsgs++];
            *w = (Z51Message){ "", 0, 0, true, "", false };
            snprintf(w->text, sizeof w->text,
                     "only %d bytes are left for the stack, from %04Xh up to %04Xh", (int)room,
                     (unsigned)end, (unsigned)(top - 1));
        }
    }
    if (r->banks && z51_asm_symbol(r->as, "@common.end", &end) && end > 0xBF00) {
        z51_err_file(
            r, -1, 0, 0,
            "with banks, what is outside them must end under BF00h (the stack is under C000h, "
            "the banks above): "
            "it reaches %04Xh; move functions or data into a bank { }",
            (unsigned)end);
        return;
    }
    for (size_t i = 0; i < z51_asm_line_count(r->as); i++) {
        const Z51AsmLine *l = z51_asm_line_at(r->as, i);
        Z51SourcePos at;
        if (l->file != 0) {
            at = (Z51SourcePos){ z51_load_file(r, z51_asm_file_name(r->as, l->file)), l->line,
                                 0 }; /* an import asm */
        } else if (l->line < 1 || l->line > r->nmap) {
            continue;
        } else {
            at = r->map[l->line - 1];
        }
        if (at.line <= 0 || at.file < 0) {
            continue;
        }
        int bank = r->banks && l->address >= 0xC000 ? l->bank : -1;
        Z51Line *last = r->nlines ? &r->lines[r->nlines - 1] : NULL;
        if (last && last->file == at.file && last->line == at.line &&
            last->address + last->length == l->address && last->bank == bank &&
            last->copy == at.copy) {
            last->length = (uint16_t)(last->length + l->length);
            continue;
        }
        r->lines = z51_grow(r->lines, &r->caplines, r->nlines + 1, sizeof *r->lines);
        r->lines[r->nlines++] = (Z51Line){ at.file, at.line, l->address, l->length, bank, at.copy };
    }
    /* the registers' ranges: each mark is at the address of the first instruction after it */
    if (r->nlive) {
        r->live_lo = core_alloc_zero((size_t)r->nlive * sizeof *r->live_lo);
        r->live_hi = core_alloc_zero((size_t)r->nlive * sizeof *r->live_hi);
        int32_t *addr = z51_line_addrs(r);
        Z51Lines L = z51_split_out(r);
        for (int i = 0; i < L.n; i++) {
            int id;
            bool closes = !strncmp(L.text[i], ";@end live ", 11);
            if ((closes ? sscanf(L.text[i] + 11, "%d", &id)
                        : sscanf(L.text[i], ";@live %d", &id)) != 1 ||
                id < 1 || id > r->nlive) {
                continue; /* (sscanf gives -1 on an empty line) */
            }
            int j = i + 1;
            while (j < L.n && addr[j] < 0) {
                j++;
            }
            uint16_t a = j < L.n ? (uint16_t)addr[j] : 0;
            if (closes) {
                r->live_hi[id - 1] = a;
            } else {
                r->live_lo[id - 1] = a;
            }
        }
        for (int i = 0; i < L.n; i++) {
            core_free(L.text[i]);
        }
        core_free(L.text), core_free(L.map), core_free(addr);
    }
}
