/*
 * z51/z51_pieces.c - The program's pieces placed (D-152).
 *
 * The generator writes each movable piece of the program (a function, a runtime routine, a
 * variable or a constant, the locals' area) between z51_piece_begin and z51_piece_end, and
 * leaves the holes of fixed places (round the interrupt's table, between a cartridge's vectors)
 * with z51_hole. Pieces written one after another, with nothing but comments between them, are
 * a region: their order is the layout's. Once assembled, each piece's size is known (its jumps
 * to other pieces kept long until then: z51_may_shorten), and the layout places them:
 *
 *   - each hole takes the pieces that may go there (z51_piece_begin's `holes`), the largest
 *     first, while they fit;
 *   - in each region the pieces with a constraint (aligned, or from an address) go first, the
 *     most constrained first, and the gap before each takes the others that fit, the largest
 *     first; the rest follow in the program's order. A region in the memory always there of a
 *     machine whose banks' window is in it (z51_bank_hole) keeps each piece out of the window,
 *     and the gap before it takes what fits too.
 *
 * Each piece keeps its constraints as directives (ALIGN, AROUND, the DS to its lowest address),
 * so the program is right whatever the order; the layout only decides the order. The text is
 * written again with each piece once, in its place, and assembled again, until the order no
 * longer changes (a region's start moves with what the regions before it lost to the holes).
 *
 * The labels: @region.R where region R's pieces go, @piece.N at piece N's start (before its
 * directives), @piece.N.in where its bytes start, @piece.N.end after them, @hole.K at hole K's
 * start, its DS filling it up to its end after what it holds.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------------------------------------------------------------- writing the pieces */

int z51_piece_begin(Z51 *r, Z51PieceKind kind, int32_t align, int32_t from, bool holes, int bank)
{
    char buf[200];
    int n = r->npieces;
    if (!r->region_open || (n > 0 && r->pieces[n - 1].bank != bank)) {
        snprintf(buf, sizeof buf, "@region.%d:", r->nregions++);
        z51_out_line(r, buf);
    }
    r->pieces = z51_grow(r->pieces, &r->cappieces, n + 1, sizeof *r->pieces);
    Z51Piece *p = &r->pieces[r->npieces++];
    memset(p, 0, sizeof *p);
    p->kind = kind, p->align = align > 1 ? align : 1, p->from = from, p->bank = bank;
    p->holes = holes && bank < 0 && p->align == 1 && from == 0;
    p->region = r->nregions - 1, p->hole = -1;
    snprintf(buf, sizeof buf, "@piece.%d:", n);
    z51_out_line(r, buf);
    r->piece_open = n;
    if (bank < 0 && z51_bank_hole(r)) {
        int32_t window = r->profile->banks->window;
        snprintf(buf, sizeof buf, "\taround %d,%d,@piece.%d.end-@piece.%d.in", (int)window,
                 (int)(window + r->profile->banks->size), n, n);
        z51_out_line(r, buf);
    }
    if (from) {
        snprintf(buf, sizeof buf, "\tds (%d - $) * ($ < %d)", (int)from, (int)from);
        z51_out_line(r, buf);
    }
    if (p->align > 1) {
        snprintf(buf, sizeof buf, "\talign %d", (int)p->align);
        z51_out_line(r, buf);
    }
    snprintf(buf, sizeof buf, "@piece.%d.in:", n);
    z51_out_line(r, buf);
    return n;
}

void z51_piece_end(Z51 *r, int n)
{
    char buf[40];
    snprintf(buf, sizeof buf, "@piece.%d.end:", n);
    z51_out_line(r, buf);
    r->piece_open = -1;
    r->region_open = true;
}

void z51_hole(Z51 *r, int32_t size)
{
    char buf[80];
    if (size <= 0) {
        return;
    }
    int k = r->nholes;
    r->holes = z51_grow(r->holes, &r->capholes, k + 1, sizeof *r->holes);
    r->holes[r->nholes++] = size;
    snprintf(buf, sizeof buf, "@hole.%d:", k);
    z51_out_line(r, buf);
    snprintf(buf, sizeof buf, "\tds @hole.%d+%d-$,0", k, (int)size);
    z51_out_line(r, buf);
}

bool z51_piece_marker(const char *line)
{
    return !strncmp(line, "@piece.", 7);
}

/* (z51_out_line's) a line written outside the pieces but a comment ends the region */
void z51_piece_line(Z51 *r, const char *line)
{
    if (r->piece_open < 0 && line[0] && !z51_is_comment(line) &&
        !z51_piece_marker(line) && strncmp(line, "@region.", 8)) {
        r->region_open = false;
    }
}

/* the piece a marker line starts (@piece.N:) or ends (@piece.N.end:); -1 none */
static int marker(const char *l, const char *suffix)
{
    int n, k = 0;
    if (!l || sscanf(l, "@piece.%d%n", &n, &k) != 1 || strcmp(l + k, suffix)) {
        return -1;
    }
    return n;
}

/* ---------------------------------------------------------------- measuring */

static bool label_at(const Z51 *r, const char *fmt, int n, int32_t *v)
{
    char name[48];
    snprintf(name, sizeof name, fmt, n);
    return z51_asm_symbol(r->as, name, v);
}

void z51_piece_measure(Z51 *r)
{
    for (int n = 0; n < r->npieces; n++) {
        Z51Piece *p = &r->pieces[n];
        p->present = label_at(r, "@piece.%d", n, &p->at) &&
                     label_at(r, "@piece.%d.in", n, &p->in) &&
                     label_at(r, "@piece.%d.end", n, &p->end);
    }
}

static int32_t size_of(const Z51Piece *p)
{
    return p->end - p->in;
}

Z51PieceLines z51_piece_lines(const Z51 *r, const Z51Lines *L)
{
    Z51PieceLines P = { NULL, { NULL, 0, NULL } };
    if (r->placed || !r->npieces) {
        return P;
    }
    P.piece = core_alloc(((size_t)L->n + 1) * sizeof *P.piece);
    int in = -1;
    for (int i = 0; i < L->n; i++) {
        int n = marker(L->text[i], ":");
        in = n >= 0 ? n : marker(L->text[i], ".end:") >= 0 ? -1 : in;
        P.piece[i] = in;
    }
    P.names = z51_name_index(L);
    return P;
}

/* the line where `name` is a label; -1 none (an assembly file's, an EQU's) */
static int label_line(const Z51PieceLines *P, const Z51Lines *L, const char *name)
{
    int first, n = z51_name_lines(&P->names, name, &first);
    size_t len = strlen(name);
    for (int k = 0; k < n; k++) {
        int i = z51_name_line(&P->names, first + k);
        if (L->text[i] && !strncmp(L->text[i], name, len) && L->text[i][len] == ':') {
            return i;
        }
    }
    return -1;
}

bool z51_may_shorten(const Z51PieceLines *P, const Z51Lines *L, int at, const char *target)
{
    if (!P->piece) {
        return true;
    }
    int to = label_line(P, L, target);
    return to >= 0 && P->piece[to] == P->piece[at];
}

void z51_piece_lines_free(Z51PieceLines *P)
{
    core_free(P->piece);
    if (P->names.refs) {
        z51_name_index_free(&P->names);
    }
}

/* ---------------------------------------------------------------- placing */

/* where an item may start at or after `a` */
static int32_t start_at(const Z51PlaceItem *p, int32_t a, const Z51Window *w)
{
    for (;;) {
        if (a < p->from) {
            a = p->from;
        }
        a = (a + p->align - 1) / p->align * p->align;
        if (w && a < w->end && a + p->size > w->start) {
            a = w->end;
            continue;
        }
        return a;
    }
}

static bool constrained(const Z51PlaceItem *p)
{
    return p->align > 1 || p->from > 0;
}

/* the most constrained first: from the highest address, the most aligned; else the given order */
static const Z51PlaceItem *sort_items;
static int by_constraint(const void *a, const void *b)
{
    const Z51PlaceItem *x = &sort_items[*(const int *)a], *y = &sort_items[*(const int *)b];
    if (x->from != y->from) {
        return x->from > y->from ? -1 : 1;
    }
    if (x->align != y->align) {
        return x->align > y->align ? -1 : 1;
    }
    return *(const int *)a - *(const int *)b;
}

/* the largest item of `cand` not yet placed that fits between `a` and `limit` (where it may start
 * at or after a); -1 none */
static int largest_fit(const Z51PlaceItem *it, const int *cand, int n, const bool *done,
                       int32_t a, int32_t limit, const Z51Window *w)
{
    int best = -1;
    for (int i = 0; i < n; i++) {
        const Z51PlaceItem *p = &it[cand[i]];
        if (done[cand[i]] || start_at(p, a, w) + p->size > limit) {
            continue;
        }
        if (best < 0 || p->size > it[best].size) {
            best = cand[i];
        }
    }
    return best;
}

/* a gap from `a` to `limit` filled with what fits of `cand`, the largest first (one with a
 * constraint where it may start, the gap before it filled the same way), into out; the address
 * after */
static int32_t fill(const Z51PlaceItem *it, const int *cand, int n, bool *done, int32_t a,
                    int32_t limit, const Z51Window *w, int *out, int *nout)
{
    for (int q; (q = largest_fit(it, cand, n, done, a, limit, w)) >= 0;) {
        int32_t s = start_at(&it[q], a, w);
        done[q] = true;
        fill(it, cand, n, done, a, s, w, out, nout);
        out[(*nout)++] = q;
        a = s + it[q].size;
    }
    return a;
}

int z51_place_hole(const Z51PlaceItem *it, int n, bool *done, int32_t at, int32_t size,
                   int *out)
{
    int nout = 0, nc = 0;
    int *cand = core_alloc(((size_t)n + 1) * sizeof *cand);
    for (int i = 0; i < n; i++) {
        if (!done[i] && it[i].size > 0) {
            cand[nc++] = i;
        }
    }
    fill(it, cand, nc, done, at, at + size, NULL, out, &nout);
    core_free(cand);
    return nout;
}

int z51_place(const Z51PlaceItem *it, int n, bool *done, int32_t a, const Z51Window *w,
              int *out)
{
    int nc = 0, nk = 0, nout = 0;
    int *cand = core_alloc(((size_t)n + 1) * sizeof *cand);
    int *kept = core_alloc(((size_t)n + 1) * sizeof *kept);
    for (int i = 0; i < n; i++) {
        if (!done[i]) {
            cand[nc++] = i;
            if (constrained(&it[i])) {
                kept[nk++] = i;
            }
        }
    }
    sort_items = it;
    qsort(kept, (size_t)nk, sizeof *kept, by_constraint);
    /* each constrained one (unless a gap took it), what fits in the gap before it; then the rest
     * in the given order (round the window: what fits in the gap) */
    for (int k = 0; k < nk + nc; k++) {
        int q = k < nk ? kept[k] : cand[k - nk];
        if (done[q]) {
            continue;
        }
        int32_t s = start_at(&it[q], a, w);
        done[q] = true;
        fill(it, cand, nc, done, a, s, w, out, &nout);
        out[nout++] = q;
        a = s + it[q].size;
    }
    core_free(cand), core_free(kept);
    return nout;
}

/* A plan: each region's pieces in order, each hole's */
typedef struct {
    int *order;     /* the pieces, region by region, then hole by hole */
    int *count;     /* each region's, then each hole's */
    int *first;     /* where each's start in order */
} Plan;

static bool piece_window(const Z51 *r, const Z51Piece *p, Z51Window *w)
{
    if (p->bank >= 0 || !z51_bank_hole(r)) {
        return false;
    }
    w->start = r->profile->banks->window;
    w->end = w->start + r->profile->banks->size;
    return true;
}

/* the holes' pieces, then each region's order from its start (@region.R) */
static void plan(Z51 *r, Plan *pl)
{
    int np = r->npieces, slots = r->nregions + r->nholes, nout = 0;
    Z51PlaceItem *it = core_alloc(((size_t)np + 1) * sizeof *it);
    bool *done = core_alloc_zero((size_t)np + 1), *mask = core_alloc((size_t)np + 1);
    int *got = core_alloc(((size_t)np + 1) * sizeof *got);
    pl->order = core_alloc(((size_t)np + 1) * sizeof *pl->order);
    pl->count = core_alloc_zero(((size_t)slots + 1) * sizeof *pl->count);
    pl->first = core_alloc_zero(((size_t)slots + 1) * sizeof *pl->first);
    for (int n = 0; n < np; n++) {
        const Z51Piece *p = &r->pieces[n];
        it[n] = (Z51PlaceItem){ size_of(p), p->align, p->from };
        r->pieces[n].hole = -1;
        done[n] = !p->present;
    }
    for (int k = 0; k < r->nholes; k++) {
        int32_t at;
        int slot = r->nregions + k;
        pl->first[slot] = nout;
        if (!label_at(r, "@hole.%d", k, &at)) {
            continue;
        }
        for (int n = 0; n < np; n++) {
            mask[n] = done[n] || !r->pieces[n].holes;
        }
        int m = z51_place_hole(it, np, mask, at, r->holes[k], got);
        for (int i = 0; i < m; i++) {
            done[got[i]] = true, r->pieces[got[i]].hole = k;
            pl->order[nout++] = got[i];
        }
        pl->count[slot] = m;
    }
    for (int g = 0; g < r->nregions; g++) {
        int32_t a;
        pl->first[g] = nout;
        if (!label_at(r, "@region.%d", g, &a)) {
            continue;
        }
        Z51Window win;
        const Z51Window *w = NULL;
        for (int n = 0; n < np; n++) {
            mask[n] = done[n] || r->pieces[n].region != g;
            w = !mask[n] && piece_window(r, &r->pieces[n], &win) ? &win : w;
        }
        int m = z51_place(it, np, mask, a, w, got);
        for (int i = 0; i < m; i++) {
            done[got[i]] = true;
            pl->order[nout++] = got[i];
        }
        pl->count[g] = m;
    }
    core_free(it), core_free(done), core_free(mask), core_free(got);
}

/* ---------------------------------------------------------------- writing the text again */

static int numbered(const char *l, const char *prefix)
{
    size_t m = strlen(prefix);
    int n, k = 0;
    if (!l || strncmp(l, prefix, m) || sscanf(l + m, "%d%n", &n, &k) != 1 ||
        strcmp(l + m + k, ":")) {
        return -1;
    }
    return n;
}

static bool blank(const char *l)
{
    return !l || !l[0] || z51_is_comment(l);
}

/* each piece's lines in L: from the comments before its start to its end; whether the text's
 * order is the plan's */
static bool rewrite(Z51 *r, const Plan *pl)
{
    Z51Lines L = z51_split_out(r);
    int np = r->npieces;
    int *start = core_alloc(((size_t)np + 1) * sizeof *start);
    int *stop = core_alloc(((size_t)np + 1) * sizeof *stop);
    int *now = core_alloc(((size_t)np + 1) * sizeof *now);
    int nnow = 0;
    bool *taken = core_alloc_zero((size_t)L.n + 1);
    bool *placed = core_alloc_zero((size_t)np + 1);   /* (in a region's or a hole's plan) */
    for (int slot = 0; slot < r->nregions + r->nholes; slot++) {
        for (int j = 0; j < pl->count[slot]; j++) {
            placed[pl->order[pl->first[slot] + j]] = true;
        }
    }
    for (int n = 0; n < np; n++) {
        start[n] = stop[n] = -1;
    }
    for (int i = 0; i < L.n; i++) {
        int n = marker(L.text[i], ":");
        if (n >= 0 && n < np) {
            int s = i;
            while (s > 0 && blank(L.text[s - 1]) && !taken[s - 1]) {
                s--;
            }
            start[n] = s;
        }
        n = marker(L.text[i], ".end:");
        if (n >= 0 && n < np && start[n] >= 0 && placed[n]) {
            stop[n] = i;
            for (int j = start[n]; j <= i; j++) {
                taken[j] = true;
            }
            now[nnow++] = n;
        }
    }
    /* the plan's sequence in the text's places: compared with the text's */
    int *want = core_alloc(((size_t)np + 1) * sizeof *want), nwant = 0;
    for (int i = 0; i < L.n; i++) {
        int g = numbered(L.text[i], "@region."), k = numbered(L.text[i], "@hole.");
        int slot = g >= 0 && g < r->nregions ? g : k >= 0 && k < r->nholes ? r->nregions + k : -1;
        for (int j = 0; slot >= 0 && j < pl->count[slot]; j++) {
            want[nwant++] = pl->order[pl->first[slot] + j];
        }
    }
    bool same = nwant == nnow && !memcmp(want, now, (size_t)nnow * sizeof *now);
    if (!same) {
        Z51Lines M = { 0 };
        M.r = L.r;
        M.text = core_alloc(((size_t)L.n + 1) * sizeof *M.text);
        M.map = core_alloc(((size_t)L.n + 1) * sizeof *M.map);
        for (int i = 0; i < L.n; i++) {
            if (taken[i]) {
                continue;
            }
            M.text[M.n] = L.text[i], M.map[M.n++] = L.map[i];
            int g = numbered(L.text[i], "@region."), k = numbered(L.text[i], "@hole.");
            int slot = g >= 0 && g < r->nregions ? g : k >= 0 && k < r->nholes ? r->nregions + k
                                                                                : -1;
            for (int j = 0; slot >= 0 && j < pl->count[slot]; j++) {
                int n = pl->order[pl->first[slot] + j];
                for (int l = start[n]; l <= stop[n]; l++) {
                    M.text[M.n] = L.text[l], M.map[M.n++] = L.map[l];
                }
            }
        }
        core_free(L.text), core_free(L.map);
        L = M;
    }
    z51_join_out(r, &L);
    core_free(start), core_free(stop), core_free(now), core_free(want), core_free(taken);
    core_free(placed);
    return !same;
}

bool z51_place_pieces(Z51 *r)
{
    Plan pl;
    if (!r->npieces) {
        return false;
    }
    z51_piece_measure(r);
    plan(r, &pl);
    bool changed = rewrite(r, &pl);
    core_free(pl.order), core_free(pl.count), core_free(pl.first);
    return changed;
}

/* ---------------------------------------------------------------- the summary's */

/* a piece's bytes with its padding, the banks' window left out */
static int32_t piece_bytes(const Z51 *r, const Z51Piece *p)
{
    return (int32_t)z51_span(r, p->at, p->end);
}

void z51_piece_totals(const Z51 *r, int bank, Z51PieceTotals *t)
{
    memset(t, 0, sizeof *t);
    int32_t *used = core_alloc_zero(((size_t)r->nholes + 1) * sizeof *used);
    for (int n = 0; n < r->npieces; n++) {
        const Z51Piece *p = &r->pieces[n];
        if (!p->present || p->bank != bank) {
            continue;
        }
        t->bytes[p->kind] += piece_bytes(r, p);
        if (p->hole >= 0 && p->hole < r->nholes) {
            used[p->hole] += size_of(p);
            t->in_holes[p->kind] += size_of(p);
            t->locals_in_hole |= p->kind == Z51_PIECE_LOCALS;
        }
    }
    for (int k = 0; bank < 0 && k < r->nholes; k++) {
        t->holes_empty += r->holes[k] - used[k];
    }
    core_free(used);
}
