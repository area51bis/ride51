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
                   core_alloc(sizeof(Z51SourcePos) * (size_t)(r->nmap + 1)), 0, r };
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

/* a byte register as one letter: a, or z51_rg_names' in its order (b c d e, X for IXH, Y for IXL,
 * h l); 0 none */
static const char RG_LETTERS[Z51_RG_N + 1] = "bcdeXYhl";

static char reg_letter(const char *n)
{
    int g = z51_byte_reg(n);
    return !strcmp(n, "a") ? 'a' : g >= 0 ? RG_LETTERS[g] : 0;
}

static const char *reg_of_letter(char c)
{
    const char *at = c && c != 'a' ? strchr(RG_LETTERS, c) : NULL;
    return c == 'a' ? "a" : at ? z51_rg_names[at - RG_LETTERS] : "";
}

/* LD x,y between two of A B C D E H L IXH IXL: x and y as letters (reg_letter) */
static bool byte_copy(const char *l, char *x, char *y)
{
    char rx[8], ry[8];
    int used = 0;
    if (sscanf(l, "\tld %7[a-z],%7[a-z]%n", rx, ry, &used) != 2 || l[used]) {
        return false;
    }
    *x = reg_letter(rx), *y = reg_letter(ry);
    return *x && *y;
}

/* is register r (one of B C D E) written, along straight code from line j, before anything reads
 * it? (a label, a jump, a call, a return, an asm { }: it may be read there) */
static bool written_first(Z51Lines *L, const bool *own, int j, char r)
{
    int bit = r == 'b' ? Z51_RG_B : r == 'c' ? Z51_RG_C : r == 'd' ? Z51_RG_D : Z51_RG_E;
    const char *pair = r == 'b' || r == 'c' ? "bc" : "de";
    char whole[8], popped[8], mine[8];
    snprintf(whole, sizeof whole, "\tld %s,", pair);
    snprintf(popped, sizeof popped, "\tpop %s", pair);
    snprintf(mine, sizeof mine, "\tld %c,", r);
    for (int steps = 0; j >= 0 && steps < 32; j = z51_next_line(L, j), steps++) {
        const char *l = L->text[j];
        char mn[16];
        const char *ops;
        if (own[j] || z51_is_label(l) || !z51_split_insn(l, mn, sizeof mn, &ops)) {
            return false;
        }
        if (!strncmp(l, whole, strlen(whole)) || !strcmp(l, popped)) {
            return true;
        }
        if (!strncmp(l, mine, strlen(mine))) {
            char src[104];
            snprintf(src, sizeof src, "\tld a,%s", l + strlen(mine)); /* (what its source reads) */
            return !(z51_line_regs(src, NULL, 0) & bit);
        }
        if (!strcmp(mn, "jp") || !strcmp(mn, "jr") || !strcmp(mn, "djnz") || !strcmp(mn, "call") ||
            !strcmp(mn, "ret") || !strcmp(mn, "reti") || !strcmp(mn, "retn") ||
            !strcmp(mn, "rst") || z51_line_regs(l, NULL, 0) & bit) {
            return false;
        }
    }
    return false;
}

/* after LD x,y: the same copy, or the one back (LD y,x), further on along straight code (from line
 * j) with x and y unchanged there (the compiler's lines or an asm { }'s), -1 none */
static int copy_again(Z51Lines *L, const bool *own, int j, char x, char y)
{
    bool ix = x == 'X' || x == 'Y' || y == 'X' || y == 'Y';
    int regs = (x == 'X' || x == 'Y' ? 0 : hv_bit(x)) | (y == 'X' || y == 'Y' ? 0 : hv_bit(y));
    char same[16], back[16];
    snprintf(same, sizeof same, "\tld %s,%s", reg_of_letter(x), reg_of_letter(y));
    snprintf(back, sizeof back, "\tld %s,%s", reg_of_letter(y), reg_of_letter(x));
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
        char d, sr;
        if (byte_copy(q, &d, &sr)) { /* one register written: the pair's other half stays */
            if (d == x || d == y) {
                return -1;
            }
            continue;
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
        if (ch < 0 || ch & regs || (ix && z51_line_regs(q, NULL, 0) & (Z51_RG_IXH | Z51_RG_IXL))) {
            return -1; /* (IXH / IXL: any instruction that names IX may change them) */
        }
    }
    return -1;
}

/* LD x,r taken out (line k) where the range of r's variable ended (;@end live just after it): the
 * next instruction goes in its place, before the marks, when it leaves r alone, so the debugger
 * still finds the variable at the start of the line that used it last */
static void live_on(Z51Lines *L, const bool *own, int k, char r)
{
    if (r == 'X' || r == 'Y') {
        return; /* (what changes IXH / IXL: not told by z51_insn_changes) */
    }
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

/* ---- jumps to jumps ---- */

typedef struct {
    char *name;
    int line;
} LabelLine;

static int by_label(const void *a, const void *b)
{
    return strcmp(((const LabelLine *)a)->name, ((const LabelLine *)b)->name);
}

/* JP / JR [cc,]x: its condition ("" none) and its target; false for another line or JP (HL) */
static bool plain_jump(const char *l, char *cc, size_t ccn, char *to, size_t ton)
{
    if (strncmp(l, "\tjp ", 4) && strncmp(l, "\tjr ", 4)) {
        return false;
    }
    const char *op = l + 4, *comma = strchr(op, ',');
    cc[0] = 0;
    if (comma) {
        snprintf(cc, ccn, "%.*s", (int)(comma - op), op);
        if (!z51_cond_word(cc)) {
            return false;
        }
        op = comma + 1;
    }
    snprintf(to, ton, "%s", op);
    return to[0] && to[0] != '(' && !strchr(to, ';');
}

/* a jump to a jump goes to the last one's target; one to a RET is that RET (RET cc for a
 * conditional one: a byte less, and faster both ways). The compiler's lines only, on both ends */
static void thread_jumps(Z51Lines *L, const bool *own)
{
    LabelLine *labels = NULL;
    int n = 0, cap = 0;
    for (int i = 0; i < L->n; i++) {
        char name[300];
        if (L->text[i] && !own[i] && z51_label_name(L->text[i], name, sizeof name)) {
            labels = z51_grow(labels, &cap, n + 1, sizeof *labels);
            labels[n++] = (LabelLine){ core_str_dup(name), i };
        }
    }
    qsort(labels, (size_t)n, sizeof *labels, by_label);
    for (int i = 0; i < L->n; i++) {
        char cc[8], to[300], next[300], cc2[8];
        if (!L->text[i] || own[i] || !plain_jump(L->text[i], cc, sizeof cc, to, sizeof to)) {
            continue;
        }
        bool ret = false, moved = false;
        for (int hops = 0; hops < 8; hops++) {
            LabelLine key = { to, 0 }, *at = n ? bsearch(&key, labels, (size_t)n, sizeof *labels,
                                                          by_label)
                                                : NULL;
            int q = at ? at->line : -1;
            while (q >= 0 && L->text[q] && z51_is_label(L->text[q]) &&
                   !z51_piece_marker(L->text[q])) {
                q = z51_next_line(L, q);
            }
            if (q < 0 || own[q] || q == i || z51_piece_marker(L->text[q])) {
                break; /* (at a piece's end: what follows is another piece, which may move) */
            }
            if (!strcmp(L->text[q], "\tret")) {
                ret = true;
                break;
            }
            if (!plain_jump(L->text[q], cc2, sizeof cc2, next, sizeof next) || cc2[0] ||
                !strcmp(next, to)) {
                break;
            }
            snprintf(to, sizeof to, "%s", next), moved = true;
        }
        if (ret || moved) {
            char buf[320];
            if (ret) {
                snprintf(buf, sizeof buf, "\tret%s%s", cc[0] ? " " : "", cc);
            } else {
                snprintf(buf, sizeof buf, "\tjp %s%s%s", cc, cc[0] ? "," : "", to);
            }
            core_free(L->text[i]);
            L->text[i] = core_str_dup(buf);
        }
    }
    for (int k = 0; k < n; k++) {
        core_free(labels[k].name);
    }
    core_free(labels);
}

/* small, sure things: a value read back just after it was written, a push undone at once, a jump
 * to the next line, OR A after AND; jumps to jumps */
void z51_peephole(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    thread_jumps(&L, own);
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
            int used = 0; /* (sscanf counts the address even when the rest of the line differs) */
            char cx, cy;
            if (byte_copy(a, &cx, &cy) && cx != cy) {
                int k = copy_again(&L, own, j, cx, cy);
                char kx, ky;
                if (k >= 0 && byte_copy(L.text[k], &kx, &ky)) { /* ld b,a / ... / ld a,b */
                    char read = ky;
                    z51_drop(&L, k), more = true;
                    live_on(&L, own, k, read);
                    continue;
                }
            }
            /* LD r,x (r of B C D E) written again before it is read: it goes (near, along
             * straight code; or along every way, jumps followed) */
            if (!strncmp(a, "\tld ", 4) && strchr("bcde", a[4]) && a[4] && a[5] == ',' &&
                (written_first(&L, own, j, a[4]) ||
                 z51_regs_dead_from(&L, j, a[4] == 'b'   ? Z51_RG_B
                                           : a[4] == 'c' ? Z51_RG_C
                                           : a[4] == 'd' ? Z51_RG_D
                                                         : Z51_RG_E))) {
                z51_drop(&L, i), more = true;
                continue;
            }
            /* LD HL,x, INC HL or DEC HL whose HL nothing reads (an argument of an inline fn
             * that never reads it): it goes (they touch no flag) */
            if ((!strncmp(a, "\tld hl,", 7) || !strcmp(a, "\tinc hl") || !strcmp(a, "\tdec hl")) &&
                z51_hl_dead_from_ret(&L, j, 0)) {
                z51_drop(&L, i), more = true;
                continue;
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
            /* PUSH HL / INC HL (up to 3) or LD DE,n / ADD HL,DE / LD D,H / LD E,L / POP HL: DE made
             * from HL, HL kept: LD D,H / LD E,L / INC DE..., or LD DE,n / EX DE,HL / ADD HL,DE /
             * EX DE,HL (the same flags) */
            if (!strcmp(a, "\tpush hl")) {
                int ln[8], n = 0, incs = 0, q = j;
                const char *add = NULL;
                if (!strncmp(L.text[q], "\tld de,", 7) && z51_next_line(&L, q) >= 0 &&
                    !own[z51_next_line(&L, q)] &&
                    !strcmp(L.text[z51_next_line(&L, q)], "\tadd hl,de")) {
                    add = L.text[q] + 7, ln[n++] = q, q = z51_next_line(&L, q), ln[n++] = q;
                    q = z51_next_line(&L, q);
                } else {
                    while (q >= 0 && !own[q] && incs < 3 && !strcmp(L.text[q], "\tinc hl")) {
                        ln[n++] = q, incs++, q = z51_next_line(&L, q);
                    }
                }
                int q2 = q >= 0 ? z51_next_line(&L, q) : -1;
                int q3 = q2 >= 0 ? z51_next_line(&L, q2) : -1;
                if (n && q3 >= 0 && !own[q] && !own[q2] && !own[q3] &&
                    !strcmp(L.text[q], "\tld d,h") && !strcmp(L.text[q2], "\tld e,l") &&
                    !strcmp(L.text[q3], "\tpop hl")) {
                    char ld[160];
                    const char *put[8];
                    int np = 0;
                    if (add) {
                        snprintf(ld, sizeof ld, "\tld de,%s", add);
                        put[np++] = ld, put[np++] = "\tex de,hl", put[np++] = "\tadd hl,de",
                        put[np++] = "\tex de,hl";
                    } else {
                        put[np++] = "\tld d,h", put[np++] = "\tld e,l";
                        for (int u = 0; u < incs; u++) {
                            put[np++] = "\tinc de";
                        }
                    }
                    int slot[12], ns = 0; /* the lines in order, their places in the source kept */
                    slot[ns++] = i;
                    for (int u = 0; u < n; u++) {
                        slot[ns++] = ln[u];
                    }
                    slot[ns++] = q, slot[ns++] = q2, slot[ns++] = q3;
                    for (int u = 0; u < ns; u++) {
                        core_free(L.text[slot[u]]);
                        L.text[slot[u]] = u < np ? core_str_dup(put[u]) : NULL;
                    }
                    more = true;
                    continue;
                }
            }
            /* LD H,B / LD L,C (or D, E) then LD A,(HL), LD (HL),A, or INC HL / DEC HL / LD B,H / LD
             * C,L: through the pair itself (LD A,(BC), INC BC...) where HL is not read after */
            char ph, pl;
            if (byte_copy(a, &ph, &pl) && ph == 'h' && (pl == 'b' || pl == 'd')) {
                int q1 = j, q2 = z51_next_line(&L, q1), q3 = q2 >= 0 ? z51_next_line(&L, q2) : -1;
                char lo[8], pair[4];
                snprintf(lo, sizeof lo, "\tld l,%c", pl == 'b' ? 'c' : 'e');
                snprintf(pair, sizeof pair, "%s", pl == 'b' ? "bc" : "de");
                if (q2 >= 0 && !own[q2] && !strcmp(L.text[q1], lo)) {
                    const char *t2 = L.text[q2];
                    char buf[32];
                    buf[0] = 0;
                    int last = q2;
                    if (!strcmp(t2, "\tld a,(hl)") || !strcmp(t2, "\tld (hl),a")) {
                        snprintf(buf, sizeof buf, t2[4] == 'a' ? "\tld a,(%s)" : "\tld (%s),a",
                                 pair);
                    } else if ((!strcmp(t2, "\tinc hl") || !strcmp(t2, "\tdec hl")) && q3 >= 0) {
                        int q4 = z51_next_line(&L, q3);
                        char back1[8], back2[8];
                        snprintf(back1, sizeof back1, "\tld %c,h", pl);
                        snprintf(back2, sizeof back2, "\tld %c,l", pl == 'b' ? 'c' : 'e');
                        if (q4 >= 0 && !own[q3] && !own[q4] && !strcmp(L.text[q3], back1) &&
                            !strcmp(L.text[q4], back2)) {
                            snprintf(buf, sizeof buf, "\t%.3s %s", t2 + 1, pair);
                            last = q4;
                        }
                    }
                    int after = buf[0] ? z51_next_line(&L, last) : -1;
                    if (after >= 0 && z51_hl_dead_from_ret(&L, after, 0)) {
                        core_free(L.text[i]);
                        L.text[i] = core_str_dup(buf);
                        for (int q = q1; q >= 0 && q <= last; q = z51_next_line(&L, q)) {
                            z51_drop(&L, q);
                        }
                        more = true;
                        continue;
                    }
                }
            }
            /* EX DE,HL / LD H,B / LD L,C / ADD HL,DE, or LD D,B / LD E,C / ADD HL,DE: ADD HL,BC
             * (the same sum and flags) where DE is not read after */
            if (!strcmp(a, "\tld d,b")) {
                int q1 = j, q2 = z51_next_line(&L, q1), q3 = q2 >= 0 ? z51_next_line(&L, q2) : -1;
                if (q3 >= 0 && !own[q2] && !strcmp(L.text[q1], "\tld e,c") &&
                    !strcmp(L.text[q2], "\tadd hl,de") &&
                    z51_regs_dead_from(&L, q3, Z51_RG_D | Z51_RG_E)) {
                    core_free(L.text[i]);
                    L.text[i] = core_str_dup("\tadd hl,bc");
                    z51_drop(&L, q1), z51_drop(&L, q2), more = true;
                    continue;
                }
            }
            if (!strcmp(a, "\tex de,hl")) {
                int q1 = j, q2 = z51_next_line(&L, q1), q3 = q2 >= 0 ? z51_next_line(&L, q2) : -1;
                int q4 = q3 >= 0 ? z51_next_line(&L, q3) : -1;
                if (q4 >= 0 && !own[q2] && !own[q3] && !strcmp(L.text[q1], "\tld h,b") &&
                    !strcmp(L.text[q2], "\tld l,c") && !strcmp(L.text[q3], "\tadd hl,de") &&
                    z51_regs_dead_from(&L, q4, Z51_RG_D | Z51_RG_E)) {
                    core_free(L.text[i]);
                    L.text[i] = core_str_dup("\tadd hl,bc");
                    z51_drop(&L, q1), z51_drop(&L, q2), z51_drop(&L, q3), more = true;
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
    Z51PieceLines P = z51_piece_lines(r, &L);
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
        if (!z51_may_shorten(&P, &L, i, target)) {
            continue;
        }
        if (z51_z80_family(r)->djnz && !strcmp(cc, "nz") && prev >= 0 && L.text[prev] &&
            !strcmp(L.text[prev], "\tdec b") && addr[prev] >= 0) {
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
    z51_piece_lines_free(&P);
    core_free(addr), core_free(own);
    z51_join_out(r, &L);
    return changed;
}

/* Whether the label at line `at` is named by another line (a jump to it, a word of it...) */
static bool label_named(const Z51Lines *L, int at)
{
    const char *label = L->text[at];
    size_t n = strcspn(label, ":");
    for (int i = 0; i < L->n; i++) {
        const char *l = L->text[i];
        if (i == at || !l || z51_is_comment(l)) {
            continue;
        }
        for (const char *p = strstr(l, label); p; p = strstr(p + 1, label)) {
            char before = p > l ? p[-1] : ' ', after = p[n];
            if (strncmp(p, label, n) == 0 && !isalnum((unsigned char)before) &&
                before != '_' && before != '.' && before != '@' &&
                !isalnum((unsigned char)after) && after != '_' && after != '.' && after != '@') {
                return true;
            }
        }
    }
    return false;
}

/* ---------------------------------------------------------------- calls last
 *
 * CALL f / RET: JP f (f's RET returns to our caller): 17 T-states and a byte less, past labels
 * nothing names (an inline fn's end); the RET kept for a label named. Last of the passes, which
 * take a JP for a jump inside the function. Not through a bank's trampoline (it reads its
 * caller's return), nor a CALL whose address is written at run time (a pointer's). */
static void tail_calls(Z51 *r)
{
    Z51Lines L = z51_split_out(r);
    bool *own = z51_lines_of_asm(&L);
    for (int i = 0; i < L.n; i++) {
        const char *l = L.text[i];
        if (!l || own[i] || strncmp(l, "\tcall ", 6) || strchr(l, ',') ||
            !strncmp(l + 6, "@far", 4) ||
            !(isalpha((unsigned char)l[6]) || l[6] == '_' || l[6] == '@')) {
            continue; /* (CALL 0: a pointer's, its address written there) */
        }
        int j = z51_next_line(&L, i);
        bool label = false;
        while (j >= 0 && z51_is_label(L.text[j])) {
            label |= label_named(&L, j), j = z51_next_line(&L, j);
        }
        if (j < 0 || own[j] || strcmp(L.text[j], "\tret")) {
            continue;
        }
        char buf[300];
        snprintf(buf, sizeof buf, "\tjp %s", l + 6);
        core_free(L.text[i]);
        L.text[i] = core_str_dup(buf);
        if (!label) {
            z51_drop(&L, j); /* (no way to it but the call's) */
        }
    }
    core_free(own);
    z51_join_out(r, &L);
}

/* ---------------------------------------------------------------- assembling */

/* The Z80's passes on the code's text */
static void z80_passes(Z51 *r)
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
    z51_peephole(r);    /* (what the loads gone left side by side) */
    z51_bits_pass(r);
    z51_locals_pass(r); /* (last of the passes on the locals: what is left names them) */
    tail_calls(r);
    z51_imm_expand(r);  /* (last: the passes leave its uses alone, D-071) */
}

/* The SM83's (D-154): the Z80 family's, then its own lines made */
static void sm83_passes(Z51 *r)
{
    z80_passes(r);
    z51_sm83_lower(r);
}

/* The 6502's and the 65816's passes on the code's text */
static void m6502_passes(Z51 *r)
{
    z51_m6_peephole(r);
    z51_unread_pass(r);
    z51_locals_pass(r); /* (what no code names: an inline fn's parameter put in its body...) */
}

/* each CPU's passes, and its jumps made short once assembled (Z51Cpu's order) */
static const struct {
    void (*passes)(Z51 *r);
    bool (*relax)(Z51 *r);
} CPU_PASSES[] = { { z80_passes, z51_relax }, { m6502_passes, z51_m6_relax },
                   { m6502_passes, z51_w65816_relax }, { sm83_passes, z51_sm83_relax } };
CORE_STATIC_ASSERT(CORE_ARRAY_COUNT(CPU_PASSES) == Z51_CPU_COUNT, passes_by_cpu);

/* the text assembled again (the messages: of the first assembly, unless it fails) */
static bool assemble_again(Z51 *r)
{
    Z51Asm *again = z51_asm_create(r->reader, r->reader_user);
    bool ok = z51_asm_assemble_text(again, "<z51>", r->out);
    z51_asm_destroy(r->as);
    r->as = again;
    return ok;
}

/* jumps made short while they reach (up to 8 rounds): between pieces only once they are placed
 * (z51_may_shorten) */
static bool relax(Z51 *r)
{
    bool ok = true;
    for (int pass = 0; ok && pass < 8; pass++) {
        if (!CPU_PASSES[r->profile->cpu].relax(r)) {
            break;
        }
        ok = assemble_again(r); /* (cannot fail: reported as it is) */
    }
    return ok;
}

void z51_assemble(Z51 *r)
{
    r->words_made = false, r->placed = false;
    CPU_PASSES[r->profile->cpu].passes(r);
    r->as = z51_asm_create(r->reader, r->reader_user);
    bool ok = z51_asm_assemble_text(r->as, "<z51>", r->out) && relax(r);
    /* the pieces placed (D-152) until their order stays (a region's start moves with what those
     * before it gave to the holes); then the jumps between them made short: they only shrink, and
     * each piece keeps its constraints as directives */
    for (int round = 0; ok && round < 4 && z51_place_pieces(r); round++) {
        ok = assemble_again(r) && relax(r);
    }
    r->placed = true;
    if (ok) {
        ok = relax(r);
        z51_piece_measure(r);
    }
    if (ok) {
        z51_imm_verify(r);
    }
    bool told[Z51_BANK_COUNT] = { false };
    for (size_t i = 0; i < z51_asm_message_count(r->as); i++) {
        const Z51AsmMessage *m = z51_asm_message_at(r->as, i);
        int bank = -1;
        for (int b = 0; b < Z51_BANK_COUNT && r->banks; b++) {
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
                r->profile->banks
                    ? "the program does not fit under FFFFh: put functions or data in bank { }"
                : r->in_rom && r->profile->rom_end > 0xFFFF
                    ? "the code and the constants do not fit in the ROM: they pass FFFFh (the "
                      "cartridge's end: no mapper)"
                    : "the program does not fit in the memory: it passes FFFFh (on a 128K or "
                      "a 6128, functions and data can go in bank { })");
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
                w->file = r->files[at.file].path, w->file_id = at.file;
                w->line = at.line, w->col = 0, w->warning = true, w->info = false;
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
    int32_t rom_end = z51_rom_end(r);
    if (r->in_rom && z51_asm_symbol(r->as, "@rom.end", &end) && end > rom_end) {
        z51_err_file(r, -1, 0, 0,
                     "the code and the constants do not fit in the ROM: they reach %04Xh, past "
                     "%04Xh (%s)",
                     (unsigned)end, (unsigned)rom_end - 1u,
                     rom_end != r->profile->rom_end ? "bank 0's end, the banks after it: move "
                                                      "functions or data into a bank { }"
                     : r->profile->rom_end_is      ? r->profile->rom_end_is
                     : r->profile->rom_end < 0x8000 ? "where the cartridge's header is"
                     : r->profile->banks ? "the fixed bank's end: move functions or data into a "
                                           "bank { }"
                                         : "the cartridge's end: no mapper");
        return;
    }
    bool stack_above = r->profile->cpu != Z51_CPU_6502;   /* (the 6502's: page 1) */
    if (!r->banks && stack_above &&
        z51_asm_symbol(r->as, "@common.end", &end)) { /* the stack: what is left above */
        int32_t top = z51_memory_top(r), room = top - end;
        if (room < 256) {
            r->msgs = z51_grow(r->msgs, &r->capmsgs, r->nmsgs + 1, sizeof *r->msgs);
            Z51Message *w = &r->msgs[r->nmsgs++];
            *w = (Z51Message){ .file = "", .file_id = -1, .warning = true };
            snprintf(w->text, sizeof w->text,
                     "only %d bytes are left for the stack, from %04Xh up to %04Xh", (int)room,
                     (unsigned)end, (unsigned)(top - 1));
        }
    }
    /* with banks, what is always there leaves 256 bytes for the stack under its top; round a
     * window (the 6128's), it ends where a tape or disk can load it (the stack above) */
    int32_t below = z51_bank_hole(r) ? (int32_t)r->profile->loaded : z51_memory_top(r) - 0x100;
    if (r->banks && stack_above && z51_asm_symbol(r->as, "@common.end", &end) && end > below) {
        z51_err_file(r, -1, 0, 0,
                     "with banks, what is outside them must end under %04Xh: it reaches %04Xh; "
                     "move functions or data into a bank { }",
                     (unsigned)below, (unsigned)end);
        return;
    }
    /* a bank is its size from its window: one under FFFFh (the 6128's, a cartridge's) ends there;
     * one to FFFFh (the 128K's, the SNES's) cannot pass it (the assembler's error) */
    for (int b = 0; b < Z51_BANK_COUNT && r->banks &&
                    r->profile->banks->window + r->profile->banks->size <= 0xFFFF;
         b++) {
        char label[16];
        int32_t bank_end, end_at = r->profile->banks->window + r->profile->banks->size -
                                   r->profile->banks->tail;
        snprintf(label, sizeof label, "@bank%d.end", b);
        if (z51_asm_symbol(r->as, label, &bank_end) && bank_end > end_at) {
            z51_err_file(r, -1, 0, 0, "bank %d is full: its code and data pass %04Xh", b,
                         (unsigned)end_at - 1u);
            return;
        }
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
        int bank = z51_in_window(r, l->address) && r->banks ? l->bank : -1;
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
