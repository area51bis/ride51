/*
 * z51/z51_gen_stmt.c - Code generation: assignment, statements, functions, runtime routines.
 */
#include "z51/z51_internal.h"

#include "core/alloc.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

/* ---------------------------------------------------------------- assignment */

static void gen_bits_assign(Z51 *r, Z51Node *target, Z51Node *value)
{
    const Z51Field *f = target->f;
    Z51Node *c = target->a;
    bool word = z51_size_of(r, c->type) == 2;
    int off = f->off, half = 0;
    int32_t mask = (int32_t)((1u << f->width) - 1);
    if (!word || off + f->width <= 8 || off >= 8) { /* inside one byte */
        if (word && off >= 8) {
            half = 1, off -= 8;
        }
        if (f->width == 1 && value->kind == Z51_N_NUM) {
            if (z51_is_simple(r, c)) {
                z51_emit(r, "ld hl,%s%s", z51_ref(r, c), half ? "+1" : "");
            } else {
                z51_gen_addr(r, c), half ? z51_emit(r, "inc hl") : (void)0;
            }
            z51_emit(r, "%s %d,(hl)", value->value ? "set" : "res", off);
            return;
        }
        z51_gen_byte(r, value);
        z51_emit(r, "and %d", (int)mask);
        for (int i = 0; i < off; i++) {
            z51_emit(r, "rlca");
        }
        if (z51_is_simple(r, c)) {
            z51_emit(r, "ld b,a");
            z51_emit(r, "ld hl,%s%s", z51_ref(r, c), half ? "+1" : "");
        } else {
            z51_emit(r, "push af");
            z51_gen_addr(r, c);
            if (half) {
                z51_emit(r, "inc hl");
            }
            z51_emit(r, "pop bc");
        }
        z51_emit(r, "ld a,(hl)"), z51_emit(r, "and %d", (int)(~(mask << off) & 0xFF)),
            z51_emit(r, "or b"), z51_emit(r, "ld (hl),a");
        return;
    }
    /* across the two bytes */
    if (value->type != Z51_T_WORD) {
        z51_gen_byte(r, value), z51_emit(r, "ld l,a"), z51_emit(r, "ld h,0");
    } else {
        z51_gen_word(r, value);
    }
    z51_emit(r, "ld a,h"), z51_emit(r, "and %d", (int)(mask >> 8)), z51_emit(r, "ld h,a");
    z51_emit(r, "ld a,l"), z51_emit(r, "and %d", (int)(mask & 0xFF)), z51_emit(r, "ld l,a");
    for (int i = 0; i < off; i++) {
        z51_emit(r, "add hl,hl");
    }
    z51_emit(r, "push hl");
    z51_gen_addr(r, c);
    z51_emit(r, "pop de");
    int32_t m = ~(mask << off) & 0xFFFF;
    z51_emit(r, "ld a,(hl)"), z51_emit(r, "and %d", (int)(m & 0xFF)), z51_emit(r, "or e"),
        z51_emit(r, "ld (hl),a"), z51_emit(r, "inc hl");
    z51_emit(r, "ld a,(hl)"), z51_emit(r, "and %d", (int)(m >> 8)), z51_emit(r, "or d"),
        z51_emit(r, "ld (hl),a");
}

/* an array or a struct: copied (a literal with computed values: its constant part, then those;
 * { v }: v in the first element, spread over the rest; a short list: only its values, D-9) */
static void gen_copy(Z51 *r, Z51Node *target, Z51Node *value)
{
    int size = z51_size_of(r, target->type);
    if (value->kind == Z51_N_ARRAY && value->short_list) {
        size = value->nargs * z51_size_of(r, z51_ty(r, value->type)->elem);
    }
    if (value->kind == Z51_N_ARRAY && value->a) {
        z51_gen_assign(r, z51_element(r, target, 0), value->a);
        z51_spread_first(r, target);
        return;
    }
    if (value->kind == Z51_N_LIT && !value->constant) {
        Z51TypeInfo *t = z51_ty(r, value->type);
        Z51Node *k = z51_copy_node(r, value);
        k->constant = true, k->label = NULL; /* its data: the known fields, 0 for the rest */
        gen_copy(r, target, k);
        for (int i = 0; i < value->nargs; i++) {
            Z51Node *v = value->args[i];
            if (z51_init_ok(r, v)) {
                continue; /* in the data */
            }
            for (int q = 0; q < t->nfields; q++) {
                if (!strcmp(t->fields[q].name, value->names[i])) {
                    Z51Node *fx = z51_synth(r, Z51_N_FIELD, target, t->fields[q].type);
                    fx->f = &t->fields[q];
                    z51_gen_assign(r, fx, v);
                }
            }
        }
        return;
    }
    if (value->kind == Z51_N_ARRAY && !value->constant) {
        Z51Node *k = z51_copy_node(r, value);
        k->constant = true, k->label = NULL;
        gen_copy(r, target, k);
        for (int i = 0; i < value->nargs; i++) {
            Z51Node *v = value->args[i];
            if (z51_init_ok(r, v)) {
                continue; /* in the data */
            }
            z51_gen_assign(r, z51_element(r, target, i), v);
        }
        return;
    }
    const char *tb, *sb;
    int32_t to, so;
    bool tf = z51_fixed(r, target, &tb, &to), sf = z51_fixed(r, value, &sb, &so);
    if (tf) {
        z51_gen_addr(r, value);
        z51_emit(r, "ld de,%s", z51_addr_text(r, tb, to));
    } else {
        z51_gen_addr(r, target);
        if (sf) {
            z51_emit(r, "ex de,hl"), z51_emit(r, "ld hl,%s", z51_addr_text(r, sb, so));
        } else {
            z51_emit(r, "push hl"), z51_gen_addr(r, value), z51_emit(r, "pop de");
        }
    }
    z51_emit_copy(r, size, z51_copy_way(r, size, Z51_COPY_LDIR));
}

/* x op= y where x is not a variable (an element, a field): its address made once and the operation
 * done there. A byte: INC / DEC (HL) by 1 or 2, op n on (HL)'s byte, or y first when the address
 * keeps A; a word by a number: a byte at a time with the carry (ADD / ADC, SUB / SBC) or the mask
 * (AND, OR, XOR) */
static bool gen_rmw(Z51 *r, Z51Node *target, Z51Node *value)
{
    if (value->kind != Z51_N_BIN || !z51_same_place(value->a, target) || z51_is_simple(r, target)) {
        return false;
    }
    int op = value->op;
    if (op != '+' && op != '-' && op != '&' && op != '|' && op != '^') {
        return false;
    }
    Z51Node *y = value->b;
    int size = z51_size_of(r, target->type);
    bool num = y->kind == Z51_N_NUM;
    static const char *const ins[] = { "add a,", "sub ", "and ", "or ", "xor " };
    int k = op == '+' ? 0 : op == '-' ? 1 : op == '&' ? 2 : op == '|' ? 3 : 4;
    if (size == 1 && num) {
        int v = (int)(y->value & 0xFF);
        z51_gen_addr(r, target);
        if ((op == '+' || op == '-') && v >= 1 && v <= 2) {
            for (int i = 0; i < v; i++) {
                z51_emit(r, op == '+' ? "inc (hl)" : "dec (hl)");
            }
        } else if ((op == '+' || op == '-') && v >= 254) {
            for (int i = 0; i < 256 - v; i++) {
                z51_emit(r, op == '+' ? "dec (hl)" : "inc (hl)");
            }
        } else if ((op == '|' && v && !(v & (v - 1))) ||
                   (op == '&' && v != 0xFF && !((~v & 0xFF) & ((~v & 0xFF) - 1)))) {
            int bit = 0, m = op == '|' ? v : ~v & 0xFF; /* one bit: SET / RES n,(HL) */
            while (!(m & 1 << bit)) {
                bit++;
            }
            z51_emit(r, "%s %d,(hl)", op == '|' ? "set" : "res", bit);
        } else {
            z51_emit(r, "ld a,(hl)"), z51_emit(r, "%s%d", ins[k], v), z51_emit(r, "ld (hl),a");
        }
        return true;
    }
    bool de = false;
    if (size == 1 && z51_size_of(r, y->type) == 1 &&
        z51_addr_cheap(r, target, &de)) { /* y in A, kept while the address is made */
        z51_gen_byte(r, y);
        z51_gen_addr(r, target);
        if (op == '-') {
            z51_emit(r, "neg"), z51_emit(r, "add a,(hl)"); /* (HL) - y */
        } else {
            z51_emit(r, "%s(hl)", ins[k]);
        }
        z51_emit(r, "ld (hl),a");
        return true;
    }
    if (size == 2 && num) {
        int v = (int)(y->value & 0xFFFF), lo = v & 0xFF, hi = v >> 8;
        z51_gen_addr(r, target);
        if (op == '+' || op == '-') {
            z51_emit(r, "ld a,(hl)"), z51_emit(r, op == '+' ? "add a,%d" : "sub %d", lo),
                z51_emit(r, "ld (hl),a"), z51_emit(r, "inc hl");
            z51_emit(r, "ld a,(hl)"), z51_emit(r, op == '+' ? "adc a,%d" : "sbc a,%d", hi),
                z51_emit(r, "ld (hl),a");
        } else {
            int keep = op == '&' ? 0xFF : 0; /* a byte the mask leaves as it is */
            if (lo != keep) {
                z51_emit(r, "ld a,(hl)"), z51_emit(r, "%s%d", ins[k], lo), z51_emit(r, "ld (hl),a");
            }
            if (hi != keep) {
                z51_emit(r, "inc hl"), z51_emit(r, "ld a,(hl)"), z51_emit(r, "%s%d", ins[k], hi),
                    z51_emit(r, "ld (hl),a");
            }
        }
        return true;
    }
    return false;
}

void z51_gen_assign(Z51 *r, Z51Node *target, Z51Node *value)
{
    if (z51_is_bitfield(r, target)) {
        gen_bits_assign(r, target, value);
        return;
    }
    if (z51_is_agg(r, target->type)) {
        gen_copy(r, target, value);
        return;
    }
    if (gen_rmw(r, target, value)) {
        return;
    }
    bool w = z51_word_like(r, target->type);
    if (z51_is_simple(r, target)) {
        z51_gen_value(r, value);
        z51_emit(r, w ? "ld (%s),hl" : "ld (%s),a", z51_ref(r, target));
        return;
    }
    if (z51_is_simple(r, value)) {
        z51_gen_addr(r, target);
        if (!w) {
            if (value->kind == Z51_N_NUM) {
                z51_emit(r, "ld (hl),%d", (int)(value->value & 0xFF));
            } else {
                z51_emit(r, "ld a,(%s)", z51_ref(r, value)), z51_emit(r, "ld (hl),a");
            }
        } else {
            if (value->kind == Z51_N_NUM) {
                z51_emit(r, "ld de,%d", (int)(value->value & 0xFFFF));
            } else {
                z51_emit(r, "ld de,(%s)", z51_ref(r, value));
            }
            z51_emit(r, "ld (hl),e"), z51_emit(r, "inc hl"), z51_emit(r, "ld (hl),d");
        }
        return;
    }
    bool de = false;
    if (z51_addr_cheap(r, target, &de) && (!w || !de)) { /* the value kept in A (DE) meanwhile */
        z51_gen_value(r, value);
        if (w) {
            z51_emit(r, "ex de,hl");
        }
        z51_gen_addr(r, target);
        if (w) {
            z51_emit(r, "ld (hl),e"), z51_emit(r, "inc hl"), z51_emit(r, "ld (hl),d");
        } else {
            z51_emit(r, "ld (hl),a");
        }
        return;
    }
    z51_gen_value(r, value);
    z51_emit(r, w ? "push hl" : "push af");
    z51_gen_addr(r, target);
    if (w) {
        z51_emit(r, "pop de"), z51_emit(r, "ld (hl),e"), z51_emit(r, "inc hl"),
            z51_emit(r, "ld (hl),d");
    } else {
        z51_emit(r, "pop af"), z51_emit(r, "ld (hl),a");
    }
}

static Z51Node *var_node(Z51 *r, Z51Sym *v)
{
    Z51Node *n = z51_synth(r, Z51_N_NAME, NULL, v->type);
    n->sym = v, n->name = v->name;
    return n;
}

/* ---------------------------------------------------------------- statements */

static void fn_exit(Z51 *r)
{
    if (r->inl) {
        z51_emit(r, "jp %s", r->inl_end); /* an inline fn's return: after its body */
    } else if (r->cur->keeps || r->cur->interrupt) {
        z51_emit(r, "jp %s.@exit", r->cur->s->label);
    } else {
        z51_emit(r, "ret");
    }
}

static void gen_stmt(Z51 *r, Z51Stmt *s);
static void gen_body(Z51 *r, Z51Stmt *s)
{
    if (!s) {
        return;
    }
    if (s->kind == Z51_ST_BLOCK) {
        z51_gen_block(r, s);
    } else {
        gen_stmt(r, s);
    }
}

static Z51LoopContext *find_loop(Z51 *r, const char *name)
{
    for (int i = r->nloops - 1; i >= 0; i--) {
        if (!name || (r->loops[i].name && !strcmp(r->loops[i].name, name))) {
            return &r->loops[i];
        }
    }
    return NULL;
}

/* a for loop: the end computed once; the last value tested before the step, so a byte loop
 * can reach 255 */
static void gen_for(Z51 *r, Z51Stmt *s)
{
    Z51Sym *v = s->var;
    bool w = v->type == Z51_T_WORD;
    int32_t step = s->e3 ? s->e3->value : 1;
    const char *top = z51_new_label(r), *cont = z51_new_label(r), *end = z51_new_label(r);
    bool kend = s->e2->kind == Z51_N_NUM;
    int32_t ke = s->e2->value & (w ? 0xFFFF : 0xFF);
    const char *h = s->h1 ? s->h1->label : "";
    if (s->upto && kend) { /* ..<0: never */
        return;
    }
    /* both ends numbers: the first test known */
    bool kstart = s->e->kind == Z51_N_NUM && kend && !s->upto &&
                  (v->type == Z51_T_BYTE || w); /* (unsigned, as the tests below) */
    int32_t ks = s->e->value & (w ? 0xFFFF : 0xFF);
    if (kstart && (s->down ? ks < ke : ks > ke)) {
        return;
    }
    z51_gen_value(r, s->e);
    z51_emit(r, w ? "ld (%s),hl" : "ld (%s),a", v->label);
    if (!kend) {
        z51_gen_value(r, s->e2), z51_emit(r, w ? "ld (%s),hl" : "ld (%s),a", h);
    }
    /* the first test: to: end >= v; downto: v >= end; ..<: v >= end leaves, then the end is
     * end - 1 */
    if (kstart) {
        /* (runs at least once) */
    } else if (s->upto && !w) {
        z51_emit(r, "ld a,(%s)", v->label), z51_emit(r, "ld hl,%s", h), z51_emit(r, "cp (hl)");
        z51_emit(r, "jp nc,%s", end);
        z51_emit(r, "ld a,(%s)", h), z51_emit(r, "dec a"), z51_emit(r, "ld (%s),a", h);
    } else if (s->upto) {
        z51_emit(r, "ld hl,(%s)", v->label), z51_emit(r, "ld de,(%s)", h);
        z51_emit(r, "or a"), z51_emit(r, "sbc hl,de"), z51_emit(r, "jp nc,%s", end);
        z51_emit(r, "ld hl,(%s)", h), z51_emit(r, "dec hl"), z51_emit(r, "ld (%s),hl", h);
    } else if (!w) {
        if (!s->down) {
            if (kend) {
                z51_emit(r, "ld a,%d", (int)ke);
            } else {
                z51_emit(r, "ld a,(%s)", h);
            }
            z51_emit(r, "ld hl,%s", v->label), z51_emit(r, "cp (hl)");
        } else {
            z51_emit(r, "ld a,(%s)", v->label);
            if (kend) {
                z51_emit(r, "cp %d", (int)ke);
            } else {
                z51_emit(r, "ld hl,%s", h), z51_emit(r, "cp (hl)");
            }
        }
    } else {
        if (!s->down) {
            if (kend) {
                z51_emit(r, "ld hl,%d", (int)ke);
            } else {
                z51_emit(r, "ld hl,(%s)", h);
            }
            z51_emit(r, "ld de,(%s)", v->label);
        } else {
            z51_emit(r, "ld hl,(%s)", v->label);
            if (kend) {
                z51_emit(r, "ld de,%d", (int)ke);
            } else {
                z51_emit(r, "ld de,(%s)", h);
            }
        }
        z51_emit(r, "or a"), z51_emit(r, "sbc hl,de");
    }
    if (!s->upto && !kstart) {
        z51_emit(r, "jp c,%s", end);
    }
    z51_label(r, top);
    if (r->nloops < Z51_MAX_LOOPS) {
        r->loops[r->nloops++] = (Z51LoopContext){ s->label, end, cont };
    }
    z51_gen_block(r, s->body);
    r->nloops--;
    z51_label(r, cont);
    z51_at_line(r, s->line);
    if (step == 1 && kend) { /* the step, then the test: one jump a turn (the variable is the
                              * loop's: past the end after it, unseen) */
        if (!w) {
            z51_emit(r, "ld a,(%s)", v->label);
            if (!s->down) {
                z51_emit(r, "inc a"), z51_emit(r, "ld (%s),a", v->label);
                if (ke != 255) {
                    z51_emit(r, "cp %d", (int)ke + 1); /* (255: INC A gives 0, Z) */
                }
                z51_emit(r, "jp nz,%s", top);
            } else if (ke == 0) { /* 0: SUB 1 borrows */
                z51_emit(r, "sub 1"), z51_emit(r, "ld (%s),a", v->label),
                    z51_emit(r, "jp nc,%s", top);
            } else {
                z51_emit(r, "dec a"), z51_emit(r, "ld (%s),a", v->label),
                    z51_emit(r, "cp %d", (int)ke - 1), z51_emit(r, "jp nz,%s", top);
            }
        } else {
            z51_emit(r, "ld hl,(%s)", v->label), z51_emit(r, s->down ? "dec hl" : "inc hl"),
                z51_emit(r, "ld (%s),hl", v->label);
            int32_t past = (s->down ? ke - 1 : ke + 1) & 0xFFFF;
            if (past == 0) {
                z51_emit(r, "ld a,h"), z51_emit(r, "or l");
            } else if (past == 0xFFFF) {
                z51_emit(r, "ld a,h"), z51_emit(r, "and l"), z51_emit(r, "inc a");
            } else {
                z51_emit(r, "ld de,%d", (int)past), z51_emit(r, "or a"), z51_emit(r, "sbc hl,de");
            }
            z51_emit(r, "jp nz,%s", top);
        }
        z51_label(r, end);
        return;
    }
    if (!w) {
        if (step == 1) {
            z51_emit(r, "ld a,(%s)", v->label);
            if (kend) {
                z51_emit(r, "cp %d", (int)ke);
            } else {
                z51_emit(r, "ld hl,%s", h), z51_emit(r, "cp (hl)");
            }
            z51_emit(r, "jp z,%s", end);
            z51_emit(r, s->down ? "dec a" : "inc a");
        } else {
            if (!s->down) { /* end - v */
                if (kend) {
                    z51_emit(r, "ld a,%d", (int)ke);
                } else {
                    z51_emit(r, "ld a,(%s)", h);
                }
                z51_emit(r, "ld hl,%s", v->label), z51_emit(r, "sub (hl)");
            } else { /* v - end */
                z51_emit(r, "ld a,(%s)", v->label);
                if (kend) {
                    z51_emit(r, "sub %d", (int)ke);
                } else {
                    z51_emit(r, "ld hl,%s", h), z51_emit(r, "sub (hl)");
                }
            }
            z51_emit(r, "cp %d", (int)step), z51_emit(r, "jp c,%s", end);
            z51_emit(r, "ld a,(%s)", v->label);
            z51_emit(r, s->down ? "sub %d" : "add a,%d", (int)step);
        }
        z51_emit(r, "ld (%s),a", v->label);
    } else {
        if (step == 1) {
            z51_emit(r, "ld hl,(%s)", v->label);
            if (kend) {
                z51_emit(r, "ld de,%d", (int)ke);
            } else {
                z51_emit(r, "ld de,(%s)", h);
            }
            z51_emit(r, "or a"), z51_emit(r, "sbc hl,de"), z51_emit(r, "jp z,%s", end);
            z51_emit(r, "ld hl,(%s)", v->label), z51_emit(r, s->down ? "dec hl" : "inc hl");
        } else {
            if (!s->down) {
                if (kend) {
                    z51_emit(r, "ld hl,%d", (int)ke);
                } else {
                    z51_emit(r, "ld hl,(%s)", h);
                }
                z51_emit(r, "ld de,(%s)", v->label);
            } else {
                z51_emit(r, "ld hl,(%s)", v->label);
                if (kend) {
                    z51_emit(r, "ld de,%d", (int)ke);
                } else {
                    z51_emit(r, "ld de,(%s)", h);
                }
            }
            z51_emit(r, "or a"), z51_emit(r, "sbc hl,de");
            z51_emit(r, "ld de,%d", (int)step), z51_emit(r, "or a"), z51_emit(r, "sbc hl,de"),
                z51_emit(r, "jp c,%s", end);
            z51_emit(r, "ld hl,(%s)", v->label),
                z51_emit(r, "ld de,%d", (int)((s->down ? -step : step) & 0xFFFF)),
                z51_emit(r, "add hl,de");
        }
        z51_emit(r, "ld (%s),hl", v->label);
    }
    z51_emit(r, "jp %s", top);
    z51_label(r, end);
}

/* for e in a: e holds the element's address; a count of the elements left (none with while
 * alone: for c in s while c != 0) */
static void gen_forin(Z51 *r, Z51Stmt *s)
{
    Z51Sym *e = s->var, *cnt = s->h1,
           *ptr = s->byaddr ? s->var : s->h2; /* ptr: the element's address */
    int esize = z51_size_of(r, s->elem);
    Z51Node *base = s->e2->kind == Z51_N_SLICE ? s->e2->a : s->e2;
    const char *top = z51_new_label(r), *cont = z51_new_label(r), *end = z51_new_label(r);
    if (s->e) { /* a slice: its first element */
        z51_gen_addr(r, s->e);
    } else if (z51_kind_of(r, base->type) == Z51_TY_PTR) {
        z51_gen_word(r, base);
    } else {
        z51_gen_addr(r, base);
    }
    z51_emit(r, "ld (%s),hl", ptr->label);
    if (s->var2) { /* a second array's pointer (index_to_pointer) */
        z51_gen_addr(r, s->e4), z51_emit(r, "ld (%s),hl", s->var2->label);
    }
    if (cnt && s->count >= 0) {
        if (s->count == 0) {
            z51_emit(r, "jp %s", end);
        } else if (cnt->type == Z51_T_BYTE) {
            z51_emit(r, "ld a,%d", (int)(s->count & 0xFF)), z51_emit(r, "ld (%s),a", cnt->label);
        } else {
            z51_emit(r, "ld hl,%d", (int)s->count), z51_emit(r, "ld (%s),hl", cnt->label);
        }
    } else if (cnt) { /* counted when it runs: none, none of the loop */
        if (cnt->type == Z51_T_BYTE) {
            z51_gen_byte(r, s->e3), z51_emit(r, "ld (%s),a", cnt->label), z51_emit(r, "or a");
        } else {
            z51_gen_word(r, s->e3), z51_emit(r, "ld (%s),hl", cnt->label);
            z51_emit(r, "ld a,h"), z51_emit(r, "or l");
        }
        z51_emit(r, "jp z,%s", end);
    }
    if (s->idx) {
        if (s->idx->type == Z51_T_BYTE) {
            z51_emit(r, "xor a"), z51_emit(r, "ld (%s),a", s->idx->label);
        } else {
            z51_emit(r, "ld hl,0"), z51_emit(r, "ld (%s),hl", s->idx->label);
        }
    }
    z51_label(r, top);
    if (!s->byaddr) { /* the value: a copy */
        z51_emit(r, "ld hl,(%s)", ptr->label);
        if (esize == 1) {
            z51_emit(r, "ld a,(hl)"), z51_emit(r, "ld (%s),a", e->label);
        } else {
            z51_emit(r, "ld a,(hl)"), z51_emit(r, "inc hl"), z51_emit(r, "ld h,(hl)"),
                z51_emit(r, "ld l,a"), z51_emit(r, "ld (%s),hl", e->label);
        }
    }
    if (s->cond) { /* ... while: on only while it holds */
        z51_gen_cond(r, s->cond, end, false);
    }
    if (r->nloops < Z51_MAX_LOOPS) {
        r->loops[r->nloops++] = (Z51LoopContext){ s->label, end, cont };
    }
    z51_gen_block(r, s->body);
    r->nloops--;
    z51_label(r, cont);
    z51_at_line(r, s->line);
    /* the next element (past the last after the last: the pointer is the loop's, unseen), then the
     * count: one jump a turn */
    z51_emit(r, "ld hl,(%s)", ptr->label);
    z51_add_hl(r, esize * s->step);
    z51_emit(r, "ld (%s),hl", ptr->label);
    if (s->var2) {
        z51_emit(r, "ld hl,(%s)", s->var2->label);
        z51_add_hl(r, z51_size_of(r, s->e4->type) * s->step);
        z51_emit(r, "ld (%s),hl", s->var2->label);
    }
    if (s->idx) {
        if (s->idx->type == Z51_T_BYTE) {
            z51_emit(r, "ld hl,%s", s->idx->label), z51_emit(r, "inc (hl)");
        } else {
            z51_emit(r, "ld hl,(%s)", s->idx->label), z51_emit(r, "inc hl"),
                z51_emit(r, "ld (%s),hl", s->idx->label);
        }
    }
    if (!cnt) {
        z51_emit(r, "jp %s", top);
    } else if (cnt->type == Z51_T_BYTE) {
        z51_emit(r, "ld hl,%s", cnt->label), z51_emit(r, "dec (hl)");
        z51_emit(r, "jp nz,%s", top);
    } else {
        z51_emit(r, "ld hl,(%s)", cnt->label), z51_emit(r, "dec hl"),
            z51_emit(r, "ld (%s),hl", cnt->label), z51_emit(r, "ld a,h"), z51_emit(r, "or l");
        z51_emit(r, "jp nz,%s", top);
    }
    z51_label(r, end);
}

/* whether assembly text may change or read B (a call may, (c) reads it as a port's high byte) */
static bool uses_b(const char *t, size_t n)
{
    static const char *const ins[] = { "call", "rst",  "djnz", "ldir", "lddr", "cpir", "cpdr",
                                       "inir", "indr", "otir", "otdr", "ini",  "ind",  "outi",
                                       "outd", "exx",  "ldi",  "ldd",  "cpi",  "cpd",  NULL };
    const char *end = t + n;
    while (t < end) {
        const char *e = memchr(t, '\n', (size_t)(end - t));
        if (!e) {
            e = end;
        }
        bool first = true;
        for (const char *p = t; p < e && *p != ';';) {
            if (!isalnum((unsigned char)*p) && *p != '(') {
                p++;
                continue;
            }
            if (*p == '(') {
                if (p + 2 < e && z51_lower(p[1]) == 'c' && p[2] == ')') {
                    return true;
                }
                p++;
                continue;
            }
            const char *q = p;
            while (q < e && isalnum((unsigned char)*q)) {
                q++;
            }
            size_t len = (size_t)(q - p);
            bool label = q < e && *q == ':';
            if (first && !label && t[0] == '\t') {
                for (int k = 0; ins[k]; k++) {
                    if (len == strlen(ins[k]) && !z51_nocase_n(p, ins[k], len)) {
                        return true;
                    }
                }
            }
            if (!label &&
                ((len == 1 && z51_lower(*p) == 'b') || (len == 2 && !z51_nocase_n(p, "bc", 2)))) {
                return true;
            }
            if (!label) {
                first = false;
            }
            p = q;
        }
        t = e + 1;
    }
    return false;
}

/* one line of the assembly replaced (its source line kept) */
static void replace_line(Z51 *r, int line, const char *text)
{
    char *p = r->out;
    for (int i = 0; i < line && p; i++) {
        p = strchr(p, '\n'), p = p ? p + 1 : NULL;
    }
    if (!p) {
        return;
    }
    char *e = strchr(p, '\n');
    size_t old = (size_t)(e - p), n = strlen(text);
    if (r->outlen + n - old + 1 > r->outcap) {
        size_t at = (size_t)(p - r->out);
        r->outcap = r->outlen + n + 64;
        r->out = core_realloc(r->out, r->outcap);
        p = r->out + at, e = p + old;
    }
    memmove(p + n, e, r->outlen - (size_t)(e - r->out) + 1);
    memcpy(p, text, n);
    r->outlen = r->outlen + n - old;
}

static void gen_repeat(Z51 *r, Z51Stmt *s)
{
    int unroll = z51_repeat_unroll(r, s); /* speed (B-10): the body n times */
    if (unroll) {
        const char *end = z51_new_label(r);
        if (r->nloops < Z51_MAX_LOOPS) {
            r->loops[r->nloops++] = (Z51LoopContext){ s->label, end, end };
        }
        for (int i = 0; i < unroll; i++) {
            z51_gen_block(r, s->body);
        }
        r->nloops--;
        z51_label(r, end);
        return;
    }
    Z51Sym *cnt = s->h1;
    bool w = cnt->type == Z51_T_WORD;
    const char *top = z51_new_label(r), *cont = z51_new_label(r), *end = z51_new_label(r);
    z51_gen_value(r, s->e);
    int init = r->nmap;
    z51_emit(r, w ? "ld (%s),hl" : "ld (%s),a", cnt->label);
    z51_label(r, top);
    size_t body = r->outlen;
    if (r->nloops < Z51_MAX_LOOPS) {
        r->loops[r->nloops++] = (Z51LoopContext){ s->label, end, cont };
    }
    z51_gen_block(r, s->body);
    r->nloops--;
    z51_label(r, cont);
    z51_at_line(r, s->line);
    if (!w &&
        !uses_b(r->out + body,
                r->outlen - body)) { /* B the counter: dec b / jp nz, made DJNZ when it reaches */
        replace_line(r, init, "\tld b,a");
        z51_emit(r, "dec b");
        z51_emit(r, "jp nz,%s", top);
        z51_label(r, end);
        return;
    }
    if (!w) {
        z51_emit(r, "ld hl,%s", cnt->label), z51_emit(r, "dec (hl)");
    } else {
        z51_emit(r, "ld hl,(%s)", cnt->label), z51_emit(r, "dec hl"),
            z51_emit(r, "ld (%s),hl", cnt->label), z51_emit(r, "ld a,h"), z51_emit(r, "or l");
    }
    z51_emit(r, "jp nz,%s", top);
    z51_label(r, end);
}

/* compares in a row (the value stays in A or HL); then the cases */
void z51_gen_match(Z51 *r, Z51Node **los, Z51Node **his, int n, bool w, const char *to)
{
    int32_t max = w ? 0xFFFF : 0xFF;
    for (int k = 0; k < n; k++) {
        int32_t lo = los[k]->value & max, hi = his[k] ? his[k]->value & max : lo;
        const char *next = NULL;
        if (lo == hi) {
            if (w) {
                z51_emit(r, "ld de,%d", (int)lo), z51_emit(r, "or a"), z51_emit(r, "sbc hl,de"),
                    z51_emit(r, "add hl,de");
            } else if (lo == 0) {
                z51_emit(r, "or a"); /* (Z as CP 0's, a byte and 3 T-states less) */
            } else {
                z51_emit(r, "cp %d", (int)lo);
            }
            z51_emit(r, "jp z,%s", to);
            continue;
        }
        if (lo) {
            next = z51_new_label(r);
            if (w) {
                z51_emit(r, "ld de,%d", (int)lo), z51_emit(r, "or a"), z51_emit(r, "sbc hl,de"),
                    z51_emit(r, "add hl,de");
            } else {
                z51_emit(r, "cp %d", (int)lo);
            }
            z51_emit(r, "jr c,%s", next);
        }
        if (hi == max) {
            z51_emit(r, "jp %s", to);
        } else {
            if (w) {
                z51_emit(r, "ld de,%d", (int)(hi + 1)), z51_emit(r, "or a"),
                    z51_emit(r, "sbc hl,de"), z51_emit(r, "add hl,de");
            } else {
                z51_emit(r, "cp %d", (int)(hi + 1));
            }
            z51_emit(r, "jp c,%s", to);
        }
        if (next) {
            z51_label(r, next);
        }
    }
}

static void gen_when(Z51 *r, Z51Stmt *s)
{
    bool w = z51_word_like(r, s->e->type);
    int32_t max = w ? 0xFFFF : 0xFF;
    z51_gen_value(r, s->e);
    const char **lc = z51_alloc(r, sizeof(char *) * (size_t)(s->ncases ? s->ncases : 1));
    const char *els = z51_new_label(r), *end = z51_new_label(r);
    for (int i = 0; i < s->ncases; i++) {
        lc[i] = z51_new_label(r);
    }
    /* a byte's cases: a table of jumps or compares (z51_when_by_table: balanced, dense cases of 5
     * values or more over at most twice as many; or by B-10's mode) */
    int32_t vmin = max, vmax = 0, nv = 0;
    int singles = 0, ranges = 0;
    for (int i = 0; i < s->ncases; i++) {
        for (int k = 0; k < s->cases[i].n; k++) {
            int32_t lo = s->cases[i].lo[k]->value & max,
                    hi = s->cases[i].hi[k] ? s->cases[i].hi[k]->value & max : lo;
            if (lo < vmin) {
                vmin = lo;
            }
            if (hi > vmax) {
                vmax = hi;
            }
            nv += hi - lo + 1;
            if (lo == hi) {
                singles++;
            } else {
                ranges++;
            }
        }
    }
    int32_t span = vmax - vmin + 1;
    if (!w && s->ncases && z51_when_by_table(r, singles, ranges, nv, span)) {
        const char *table = z51_new_label(r), *miss = s->els ? els : end;
        if (vmin) {
            z51_emit(r, "sub %d", (int)vmin);
        }
        if (span < 256) {
            z51_emit(r, "cp %d", (int)span), z51_emit(r, "jp nc,%s", miss);
        }
        z51_emit(r, "ld l,a"), z51_emit(r, "ld h,0"), z51_emit(r, "add hl,hl");
        z51_emit(r, "ld de,%s", table), z51_emit(r, "add hl,de");
        z51_emit(r, "ld a,(hl)"), z51_emit(r, "inc hl"), z51_emit(r, "ld h,(hl)"),
            z51_emit(r, "ld l,a");
        z51_emit(r, "jp (hl)");
        z51_label(r, table);
        for (int32_t v = vmin; v <= vmax; v++) {
            const char *to = miss;
            for (int i = 0; i < s->ncases; i++) {
                for (int k = 0; k < s->cases[i].n; k++) {
                    int32_t lo = s->cases[i].lo[k]->value & max,
                            hi = s->cases[i].hi[k] ? s->cases[i].hi[k]->value & max : lo;
                    if (v >= lo && v <= hi) {
                        to = lc[i];
                    }
                }
            }
            z51_emit(r, "dw %s", to);
        }
        goto bodies;
    }
    for (int i = 0; i < s->ncases; i++) {
        z51_gen_match(r, s->cases[i].lo, s->cases[i].hi, s->cases[i].n, w, lc[i]);
    }
    z51_emit(r, "jp %s", s->els ? els : end);
bodies:
    for (int i = 0; i < s->ncases; i++) {
        z51_label(r, lc[i]);
        gen_body(r, s->cases[i].body);
        if (!z51_ends_flow(s->cases[i].body)) {
            z51_emit(r, "jp %s", end);
        }
    }
    if (s->els) {
        z51_label(r, els);
        gen_body(r, s->els);
    }
    z51_label(r, end);
}

static void gen_stmt(Z51 *r, Z51Stmt *s)
{
    if (s->kind != Z51_ST_BLOCK) {
        z51_at_line(r, s->line);
    }
    switch (s->kind) {
    case Z51_ST_VAR:
        if (s->e) {
            z51_gen_assign(r, var_node(r, s->var), s->e);
        }
        return;
    case Z51_ST_ASSIGN: z51_gen_assign(r, s->target, s->e); return;
    case Z51_ST_INC:
    case Z51_ST_DEC: {
        Z51Node *t = s->target;
        const char *ins = s->kind == Z51_ST_INC ? "inc" : "dec";
        if (z51_byte_like(r, t->type)) {
            if (z51_is_simple(r, t)) {
                z51_emit(r, "ld hl,%s", z51_ref(r, t));
            } else {
                z51_gen_addr(r, t);
            }
            z51_emit(r, "%s (hl)", ins);
        } else if (z51_is_simple(r, t)) {
            z51_emit(r, "ld hl,(%s)", z51_ref(r, t)), z51_emit(r, "%s hl", ins),
                z51_emit(r, "ld (%s),hl", z51_ref(r, t));
        } else {
            z51_gen_addr(r, t);
            z51_emit(r, "ld e,(hl)"), z51_emit(r, "inc hl"), z51_emit(r, "ld d,(hl)"),
                z51_emit(r, "%s de", ins);
            z51_emit(r, "ld (hl),d"), z51_emit(r, "dec hl"), z51_emit(r, "ld (hl),e");
        }
        return;
    }
    case Z51_ST_SWAP:
        if (z51_gen_swap2(r, s)) {
            return;
        }
        for (int i = 0; i < s->n; i++) {
            z51_gen_value(r, s->values[i]);
            z51_emit(r, z51_word_like(r, s->values[i]->type) ? "push hl" : "push af");
        }
        for (int i = s->n - 1; i >= 0; i--) {
            Z51Node *t = s->targets[i];
            bool w = z51_word_like(r, t->type);
            if (z51_is_simple(r, t)) {
                z51_emit(r, w ? "pop hl" : "pop af");
                z51_emit(r, w ? "ld (%s),hl" : "ld (%s),a", z51_ref(r, t));
            } else {
                z51_gen_addr(r, t);
                if (w) {
                    z51_emit(r, "pop de"), z51_emit(r, "ld (hl),e"), z51_emit(r, "inc hl"),
                        z51_emit(r, "ld (hl),d");
                } else {
                    z51_emit(r, "pop af"), z51_emit(r, "ld (hl),a");
                }
            }
        }
        return;
    case Z51_ST_EXPR:
        if (s->e->builtin) {
            z51_gen_builtin(r, s->e);
        } else {
            z51_gen_call(r, s->e);
        }
        return;
    case Z51_ST_IF: {
        /* if c { break } (or continue): one conditional jump */
        const Z51Stmt *only = s->body->first;
        if (!s->els && only && !only->next &&
            (only->kind == Z51_ST_BREAK || only->kind == Z51_ST_CONTINUE)) {
            Z51LoopContext *l = find_loop(r, only->label);
            if (l) {
                z51_gen_cond(r, s->cond, only->kind == Z51_ST_BREAK ? l->brk : l->cont, true);
                return;
            }
        }
        const char *no = z51_new_label(r);
        z51_gen_cond(r, s->cond, no, false);
        z51_gen_block(r, s->body);
        if (s->els) {
            const char *end = z51_new_label(r);
            if (!z51_ends_flow(s->body)) {
                z51_emit(r, "jp %s", end);
            }
            z51_label(r, no);
            gen_body(r, s->els);
            z51_label(r, end);
        } else {
            z51_label(r, no);
        }
        return;
    }
    case Z51_ST_WHILE:
    case Z51_ST_LOOP:
    case Z51_ST_DO: {
        /* while: the test at the end (entered by a jump to it), one jump a turn */
        const char *top = z51_new_label(r), *cont = s->kind != Z51_ST_LOOP ? z51_new_label(r) : top,
                   *end = z51_new_label(r);
        if (s->kind == Z51_ST_WHILE) {
            z51_emit(r, "jp %s", cont);
        }
        z51_label(r, top);
        if (r->nloops < Z51_MAX_LOOPS) {
            r->loops[r->nloops++] = (Z51LoopContext){ s->label, end, cont };
        }
        z51_gen_block(r, s->body);
        r->nloops--;
        if (s->kind != Z51_ST_LOOP) {
            z51_label(r, cont);
            z51_at_line(r, s->cond->line);
            z51_gen_cond(r, s->cond, top, true);
        } else {
            z51_emit(r, "jp %s", top);
        }
        z51_label(r, end);
        return;
    }
    case Z51_ST_FOR: gen_for(r, s); return;
    case Z51_ST_FORIN: gen_forin(r, s); return;
    case Z51_ST_REPEAT: gen_repeat(r, s); return;
    case Z51_ST_WHEN: gen_when(r, s); return;
    case Z51_ST_FALL: return; /* the next case's code follows */
    case Z51_ST_BREAK:
    case Z51_ST_CONTINUE: {
        Z51LoopContext *l = find_loop(r, s->label);
        if (l) {
            z51_emit(r, "jp %s", s->kind == Z51_ST_BREAK ? l->brk : l->cont);
        }
        return;
    }
    case Z51_ST_RETURN: {
        Z51Fn *f = r->inl ? r->inl : r->cur;
        if (s->e) {
            if (f->rtype == Z51_T_BOOL && f->rreg >= Z51_F_CARRY) {
                const char *yes = z51_new_label(r);
                if (!z51_gen_flag_result(r, s->e, f->rreg == Z51_F_CARRY, yes)) {
                    /* false: no carry / not zero */
                    z51_emit(r, "%s", f->rreg == Z51_F_CARRY ? "or a" : "or 1");
                    fn_exit(r);
                    z51_label(r, yes);
                    z51_emit(r, "%s", f->rreg == Z51_F_CARRY ? "scf" : "cp a");
                }
            } else if (z51_word_like(r, f->rtype)) {
                z51_gen_word(r, s->e);
                if (f->rreg == Z51_R_DE) {
                    z51_emit(r, "ex de,hl");
                } else if (f->rreg == Z51_R_BC) {
                    z51_emit(r, "ld b,h"), z51_emit(r, "ld c,l");
                } else if (f->rreg == Z51_R_IX) {
                    z51_emit(r, "push hl"), z51_emit(r, "pop ix");
                }
            } else {
                z51_gen_byte(r, s->e);
                if (f->rreg != Z51_R_A) {
                    z51_emit(r, "ld %s,a", z51_reg_names[f->rreg]);
                }
            }
        }
        fn_exit(r);
        return;
    }
    case Z51_ST_ASM:
        z51_out_line(r, Z51_MARK_ASM);
        for (int i = 0; i < s->nasm; i++) {
            r->at = z51_unit_pos(r, r->unit, s->text_line + i);
            if (s->asm_lines[i]) {
                z51_out_line(r, s->asm_lines[i]);
            }
        }
        r->at = (Z51SourcePos){ -1, 0, 0 };
        z51_out_line(r, Z51_MARK_ASM_END);
        r->last_comment = (Z51SourcePos){ -1, 0, 0 };
        return;
    case Z51_ST_BLOCK: z51_gen_block(r, s); return;
    }
}

void z51_gen_block(Z51 *r, Z51Stmt *b)
{
    for (Z51Stmt *s = b->first; s; s = s->next) {
        gen_stmt(r, s);
    }
}

static const int keep_order[] = { Z51_R_BC, Z51_R_DE, Z51_R_HL, Z51_R_IX };

static void gen_fn_body(Z51 *r, Z51Fn *f)
{
    r->cur = f, r->unit = f->unit, r->ctx_bank = z51_fn_bank(f);
    r->last_comment = (Z51SourcePos){ -1, 0, 0 };
    for (int i = 0; i < f->nasm_refs; i++) {
        f->asm_refs[i]->needed = true;
    }
    z51_out_line(r, "");
    z51_at_line(r, f->s->line);
    z51_label(r, f->s->label);
    if (f->is_asm) {
        z51_out_line(r, Z51_MARK_ASM);
        for (int i = 0; i < f->nasm; i++) {
            r->at = z51_unit_pos(r, r->unit, f->asm_line + i);
            if (f->asm_lines[i]) {
                z51_out_line(r, f->asm_lines[i]);
            }
        }
        r->at = (Z51SourcePos){ -1, 0, 0 };
        z51_out_line(r, Z51_MARK_ASM_END);
        z51_label(r, z51_strf(r, "%s.@end", f->s->label));
        return;
    }
    if (f->interrupt) {
        z51_emit(r, "push af"); /* it keeps everything it may change */
        if (r->profile->ack) {
            z51_out_text(r, r->profile->ack);   /* (a line each: the map's lines) */
        }
    }
    for (int i = 0; i < 4; i++) {
        if (f->keeps & z51_reg_mask(keep_order[i]) || f->interrupt) {
            z51_emit(r, "push %s", z51_reg_names[keep_order[i]]);
        }
    }
    for (int i = 0; i < f->nparams; i++) {
        if (f->params[i].reg == Z51_R_A) {
            z51_emit(r, "ld (%s),a", f->params[i].var->label);
        }
    }
    for (int i = 0; i < f->nparams; i++) {
        Z51Param *p = &f->params[i];
        if (z51_reg_is_word(p->reg)) {
            z51_emit(r, "ld (%s),%s", p->var->label, z51_reg_names[p->reg]);
        } else if (p->reg && p->reg != Z51_R_A) {
            z51_emit(r, "ld a,%s", z51_reg_names[p->reg]), z51_emit(r, "ld (%s),a", p->var->label);
        }
    }
    z51_gen_block(r, f->body);
    if (!z51_ends_flow(f->body)) {
        z51_at_line(r, f->body->end_line);
        if (!f->keeps && !f->interrupt) {
            z51_emit(r, "ret");
        }
    }
    if (f->keeps || f->interrupt) {
        z51_label(r, z51_strf(r, "%s.@exit", f->s->label));
        for (int i = 3; i >= 0; i--) {
            if (f->keeps & z51_reg_mask(keep_order[i]) || f->interrupt) {
                z51_emit(r, "pop %s", z51_reg_names[keep_order[i]]);
            }
        }
        if (f->interrupt) {
            z51_emit(r, "pop af"), z51_emit(r, "ei"), z51_emit(r, "reti");
        } else {
            z51_emit(r, "ret");
        }
    }
    r->at = (Z51SourcePos){ -1, 0, 0 };
    z51_label(r, z51_strf(r, "%s.@end", f->s->label)); /* where its code ends, for the debugger */
}

/* a function's code in its own mode (D-15: its #optimize, else the program's) */
void z51_gen_fn(Z51 *r, Z51Fn *f)
{
    int program = r->optimize;
    r->optimize = z51_fn_optimize(r, f);
    gen_fn_body(r, f);
    r->optimize = program;
}

/* a runtime routine (its text starts with "@name:" after any comment lines), then @name.@end */
void z51_out_rt(Z51 *r, const char *t)
{
    z51_out_text(r, t);
    const char *at = strchr(t, '@'), *colon = at ? strchr(at, ':') : NULL;
    if (!colon) {
        return;
    }
    char buf[64];
    snprintf(buf, sizeof buf, "%.*s.@end:", (int)(colon - at), at);
    z51_out_line(r, buf);
}

void z51_out_text(Z51 *r, const char *t)
{
    while (*t) {
        const char *e = strchr(t, '\n');
        size_t n = e ? (size_t)(e - t) : strlen(t);
        char buf[200];
        snprintf(buf, sizeof buf, "%.*s", (int)n, t);
        z51_out_line(r, buf);
        t += n + (e ? 1 : 0);
    }
}
