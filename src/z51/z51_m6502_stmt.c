/*
 * z51/z51_m6502_stmt.c - The 6502's code (D-129): assignments, statements, functions.
 *
 * Loops test at their end (one jump a turn); a function's parameters are in its frame (its
 * static copies, which the caller writes), its result in A (a word's high byte in X); the
 * interrupt fn keeps A, X and Y on the stack and ends with RTI.
 */
#include "z51/z51_internal.h"

#include <stdio.h>
#include <string.h>

#define EMIT z51_emit

static void stmt(Z51 *r, Z51Stmt *s);

/* ---------------------------------------------------------------- assignments */

/* target = value for a struct or an array: its bytes by the runtime's @copy */
static void assign_bytes(Z51 *r, Z51Node *target, Z51Node *value)
{
    Z51M6Op s[3];
    int ptr = z51_ptr_to(r, target->type);
    if (z51_m6_has_call(value)) {
        z51_err_at(r, value->line, value->col, "a copy of a call's value on the 6502: not made "
                   "yet");
        return;
    }
    z51_m6_rt_slots(r, s);
    z51_m6_ptr_to(r, z51_synth(r, Z51_N_ADDR, target, ptr), &s[0]);
    z51_m6_ptr_to(r, z51_synth(r, Z51_N_ADDR, value, ptr), &s[1]);
    z51_m6_word_to(r, z51_num(r, z51_size_of(r, target->type), Z51_T_WORD), &s[2]);
    z51_m6_call_rt(r, "@copy");
}

/* Whether e's place is reached without code (A, X and Y kept): a fixed one, or through a
 * pointer in the zero page at a fixed offset */
static bool free_place(Z51 *r, Z51Node *e)
{
    Z51M6Op o;
    switch (e->kind) {
    case Z51_N_FIELD: return !e->f->width && free_place(r, e->a);
    case Z51_N_INDEX:
        return e->b->kind == Z51_N_NUM && z51_kind_of(r, e->a->type) == Z51_TY_ARRAY &&
               free_place(r, e->a);
    case Z51_N_DEREF:
        return e->a->kind == Z51_N_NAME && e->a->sym->local && !e->a->sym->at &&
               r->fast_locals;
    default: return z51_m6_operand(r, e, &o) && o.kind == Z51_M6_MEM;
    }
}

/* target = target + n or - n on a word in memory, n under 256: its low byte, the high one
 * only on a carry (inc / dec for 1) */
static bool word_step(Z51 *r, Z51Node *target, Z51Node *value)
{
    Z51M6Op o;
    if (value->kind != Z51_N_BIN || (value->op != '+' && value->op != '-') ||
        value->b->kind != Z51_N_NUM || (value->b->value & 0xFFFF) > 255 ||
        !(value->b->value & 0xFF) || !z51_same_place(value->a, target) ||
        !z51_m6_operand(r, target, &o) || o.kind != Z51_M6_MEM) {
        return false;
    }
    const char *lo = z51_m6_text(r, &o, 0), *hi = z51_m6_text(r, &o, 1), *done = z51_new_label(r);
    int n = (int)(value->b->value & 0xFF);
    bool up = value->op == '+';
    if (n == 1 && up) {
        EMIT(r, "inc %s", lo), EMIT(r, "bne %s", done), EMIT(r, "inc %s", hi);
    } else if (n == 1) {
        EMIT(r, "lda %s", lo), EMIT(r, "bne %s", done), EMIT(r, "dec %s", hi);
        z51_label(r, done);
        EMIT(r, "dec %s", lo);
        return true;
    } else {
        EMIT(r, up ? "clc" : "sec"), EMIT(r, "lda %s", lo);
        EMIT(r, "%s #%d", up ? "adc" : "sbc", n), EMIT(r, "sta %s", lo);
        EMIT(r, "%s %s", up ? "bcc" : "bcs", done), EMIT(r, "%s %s", up ? "inc" : "dec", hi);
    }
    z51_label(r, done);
    return true;
}

/* target = target + 1 or - 1 on a byte place: inc / dec */
static bool step_in_place(Z51 *r, Z51Node *target, Z51Node *value)
{
    if (value->kind != Z51_N_BIN || (value->op != '+' && value->op != '-') ||
        value->b->kind != Z51_N_NUM || (value->b->value & 0xFF) != 1 ||
        !z51_same_place(value->a, target) || z51_size_of(r, target->type) != 1) {
        return false;
    }
    Z51M6Op o;
    if (!z51_m6_operand(r, target, &o) || o.kind != Z51_M6_MEM) {
        return false;
    }
    EMIT(r, "%s %s", value->op == '+' ? "inc" : "dec", z51_m6_text(r, &o, 0));
    return true;
}

/* target = value for a far pointer: straight into a fixed place (p + n there: its address's
 * word), else through a temporary */
static void far_assign(Z51 *r, Z51Node *target, Z51Node *value)
{
    Z51M6Op o;
    Z51Node *step = value;   /* (p + n: the check's p as a word) */
    if (value->kind == Z51_N_BIN && value->a->kind == Z51_N_CAST &&
        z51_same_place(value->a->a, target)) {
        step = z51_copy_node(r, value);
        step->a = value->a->a;
    }
    if (word_step(r, target, step)) {
        return;
    }
    if (z51_m6_operand(r, target, &o) && o.kind == Z51_M6_MEM && !o.far) {
        z51_m6_far_to(r, value, &o);
        return;
    }
    Z51M6Op t = z51_m6_temp(r, 3);
    z51_m6_far_to(r, value, &t);
    z51_m6_place(r, target, &o, false);
    z51_m6_free(r, 3);
    for (int k = 0; k < 3; k++) {
        EMIT(r, "lda %s", z51_m6_text(r, &t, k)), z51_m6_use(r, "sta", &o, k);
    }
}

void z51_m6_assign(Z51 *r, Z51Node *target, Z51Node *value)
{
    Z51M6Op o, v;
    if (z51_is_agg(r, target->type)) {
        assign_bytes(r, target, value);
        return;
    }
    if (target->kind == Z51_N_FIELD && target->f->width) {
        z51_m6_bits_assign(r, target, value);
        return;
    }
    if (z51_is_far(r, target->type)) {   /* (D-142) */
        far_assign(r, target, value);
        return;
    }
    if (!z51_word_like(r, target->type)) {
        if (step_in_place(r, target, value)) {
            return;
        }
        if (z51_m6_operand(r, value, &v) && value->type != Z51_T_BOOL) {   /* the place first */
            z51_m6_place(r, target, &o, false);
            if (r->profile->cpu == Z51_CPU_65816 && v.kind == Z51_M6_IMM && !v.base &&
                !(v.value & 0xFF) && o.kind != Z51_M6_PTR && !o.far) {
                z51_m6_use(r, "stz", &o, 0);   /* (the 65816's 0 stored, A as it was) */
                return;
            }
            z51_m6_use(r, "lda", &v, 0);
            z51_m6_use(r, "sta", &o, 0);
            return;
        }
        z51_m6_byte(r, value);
        z51_m6_place(r, target, &o, true);
        z51_m6_use(r, "sta", &o, 0);
        return;
    }
    if (word_step(r, target, value)) {
        return;
    }
    if (z51_m6_operand(r, target, &o)) {
        z51_m6_word_to(r, value, &o);
        return;
    }
    if (z51_m6_operand(r, value, &v)) {   /* the place first, then the value's bytes */
        z51_m6_place(r, target, &o, false);
        for (int k = 0; k < 2; k++) {
            z51_m6_use(r, "lda", &v, k), z51_m6_use(r, "sta", &o, k);
        }
        return;
    }
    if (free_place(r, target)) {   /* the value in A and X, written there */
        z51_m6_word_ax(r, value);
        z51_m6_place(r, target, &o, false);
        z51_m6_use(r, "sta", &o, 0), EMIT(r, "txa"), z51_m6_use(r, "sta", &o, 1);
        return;
    }
    Z51M6Op t = z51_m6_temp(r, 2);
    z51_m6_word_to(r, value, &t);
    z51_m6_place(r, target, &o, false);
    z51_m6_free(r, 2);
    for (int k = 0; k < 2; k++) {
        EMIT(r, "lda %s", z51_m6_text(r, &t, k)), z51_m6_use(r, "sta", &o, k);
    }
}

/* ---------------------------------------------------------------- loops */

static void jump(Z51 *r, const char *to)
{
    EMIT(r, "jmp %s", to);
}

/* a loop's test: a statement's temporaries again */
static void test_start(Z51 *r)
{
    r->m6_tmp = r->m6_tmp_base;
}

static const Z51Flow FLOW = { z51_m6_cond, jump, z51_m6_block, stmt, test_start };

static Z51Node *var_node(Z51 *r, Z51Sym *v)
{
    Z51Node *n = z51_alloc(r, sizeof *n);
    n->kind = Z51_N_NAME, n->sym = v, n->type = v->type, n->checked = true;
    return n;
}

static Z51Node *binary(Z51 *r, int op, Z51Node *a, Z51Node *b, int type)
{
    Z51Node *n = z51_synth(r, Z51_N_BIN, a, type);
    n->op = op, n->b = b;
    return n;
}

/* for v = a to b (by k): the end worked out once; the test before the step, so a byte can
 * reach 255 */
static void for_loop(Z51 *r, Z51Stmt *s)
{
    Z51Sym *v = s->var;
    int t = v->type;
    int32_t top_value = z51_word_like(r, t) ? 0xFFFF : 0xFF;
    int32_t step = s->e3 ? s->e3->value : 1;
    const char *top = z51_new_label(r), *cont = z51_new_label(r), *end = z51_new_label(r);
    Z51Node *var = var_node(r, v), *last = s->e2;
    if (s->upto && s->e2->kind == Z51_N_NUM && !(s->e2->value & top_value)) {
        return;   /* ..<0: never */
    }
    z51_m6_assign(r, var, s->e);
    if (s->e2->kind != Z51_N_NUM) {
        z51_m6_assign(r, var_node(r, s->h1), s->e2);
        last = var_node(r, s->h1);
    }
    /* the first test: v <= end (v >= end down; v < end with ..<, its end then one less) */
    Z51Node *test;
    if (s->upto) {
        test = binary(r, '<', var, last, Z51_T_BOOL);
    } else {
        test = binary(r, s->down ? Z51_OP_GE : Z51_OP_LE, var, last, Z51_T_BOOL);
    }
    if (s->e->kind == Z51_N_NUM && last->kind == Z51_N_NUM) {   /* known: once, or never */
        int32_t a = s->e->value & top_value, b = last->value & top_value;
        if (z51_is_signed(t)) {   /* (the sign bit flipped: compared as unsigned) */
            int32_t sign = top_value ^ (top_value >> 1);
            a ^= sign, b ^= sign;
        }
        if (!(s->upto ? a < b : s->down ? a >= b : a <= b)) {
            EMIT(r, "jmp %s", end);
        }
    } else {
        z51_m6_cond(r, test, end, false);
    }
    if (s->upto) {
        if (last->kind == Z51_N_NUM) {
            last = z51_num(r, (last->value - 1) & top_value, last->type);
        } else {
            z51_m6_assign(r, last, binary(r, '-', last, z51_num(r, 1, t), t));
        }
    }
    z51_label(r, top);
    z51_loop_body(r, &FLOW, s, end, cont, 1);
    z51_label(r, cont);
    z51_at_line(r, s->line);
    if (step == 1 && last->kind == Z51_N_NUM) {   /* a known end: one more, again unless past it */
        Z51Node *past = z51_num(r, (last->value + (s->down ? -1 : 1)) & top_value, t);
        z51_m6_assign(r, var, binary(r, s->down ? '-' : '+', var, z51_num(r, 1, t), t));
        z51_m6_cond(r, binary(r, Z51_OP_NE, var, past, Z51_T_BOOL), top, true);
    } else if (step == 1) {   /* at the end: out; else one more (or less) */
        z51_m6_cond(r, binary(r, Z51_OP_EQ, var, last, Z51_T_BOOL), end, true);
        z51_m6_assign(r, var, binary(r, s->down ? '-' : '+', var, z51_num(r, 1, t), t));
        EMIT(r, "jmp %s", top);
    } else {   /* the room left (end - v, or v - end) under the step: out */
        Z51Node *left = s->down ? binary(r, '-', var, last, t) : binary(r, '-', last, var, t);
        z51_m6_cond(r, binary(r, '<', left, z51_num(r, step, t), Z51_T_BOOL), end, true);
        z51_m6_assign(r, var, binary(r, s->down ? '-' : '+', var, z51_num(r, step, t), t));
        EMIT(r, "jmp %s", top);
    }
    z51_label(r, end);
}

/* repeat n: a hidden counter, the test at the end */
static void repeat_loop(Z51 *r, Z51Stmt *s)
{
    int unroll = z51_repeat_unroll(r, s);
    const char *top = z51_new_label(r), *cont = z51_new_label(r), *end = z51_new_label(r);
    if (unroll) {
        z51_loop_body(r, &FLOW, s, end, end, unroll);
        z51_label(r, end);
        return;
    }
    Z51Node *cnt = var_node(r, s->h1);
    bool w = z51_word_like(r, s->h1->type);
    z51_m6_assign(r, cnt, s->e);   /* (0: 256 turns, a word's 65536: B-8) */
    z51_label(r, top);
    z51_loop_body(r, &FLOW, s, end, cont, 1);
    z51_label(r, cont);
    z51_at_line(r, s->line);
    if (!w) {
        EMIT(r, "dec %s", s->h1->label), z51_m6_branch(r, "ne", top);
    } else {
        const char *low = z51_new_label(r);
        EMIT(r, "lda %s", s->h1->label), EMIT(r, "bne %s", low);
        EMIT(r, "dec %s+1", s->h1->label);
        z51_label(r, low);
        EMIT(r, "dec %s", s->h1->label);
        EMIT(r, "lda %s", s->h1->label), EMIT(r, "ora %s+1", s->h1->label);
        z51_m6_branch(r, "ne", top);
    }
    z51_label(r, end);
}

/* for e in a: a pointer to the element moved along; a count of those left */
static void for_in(Z51 *r, Z51Stmt *s)
{
    Z51Sym *e = s->var, *cnt = s->h1, *ptr = s->byaddr ? s->var : s->h2;
    int esize = z51_size_of(r, s->elem);
    Z51Node *base = s->e2->kind == Z51_N_SLICE ? s->e2->a : s->e2, *pn = var_node(r, ptr);
    const char *top = z51_new_label(r), *cont = z51_new_label(r), *end = z51_new_label(r);
    int pt = z51_ptr_to(r, s->elem);
    if (s->e) {
        z51_m6_assign(r, pn, z51_synth(r, Z51_N_ADDR, s->e, pt));
    } else if (z51_kind_of(r, base->type) == Z51_TY_PTR) {
        z51_m6_assign(r, pn, base);
    } else {
        z51_m6_assign(r, pn, z51_synth(r, Z51_N_ADDR, base, pt));
    }
    if (s->var2) {
        z51_m6_assign(r, var_node(r, s->var2),
                      z51_synth(r, Z51_N_ADDR, s->e4, z51_ptr_to(r, s->e4->type)));
    }
    if (cnt) {
        Z51Node *cn = var_node(r, cnt);
        if (s->count == 0) {
            EMIT(r, "jmp %s", end);
        }
        z51_m6_assign(r, cn, s->count >= 0 ? z51_num(r, s->count, cnt->type) : s->e3);
        if (s->count < 0) {
            z51_m6_cond(r, binary(r, Z51_OP_EQ, cn, z51_num(r, 0, cnt->type), Z51_T_BOOL), end,
                        true);
        }
    }
    if (s->idx) {
        z51_m6_assign(r, var_node(r, s->idx), z51_num(r, 0, s->idx->type));
    }
    z51_label(r, top);
    if (!s->byaddr) {   /* the value: a copy */
        z51_m6_assign(r, var_node(r, e), z51_synth(r, Z51_N_DEREF, pn, s->elem));
    }
    if (s->cond) {
        z51_m6_cond(r, s->cond, end, false);
    }
    z51_loop_body(r, &FLOW, s, end, cont, 1);
    z51_label(r, cont);
    z51_at_line(r, s->line);
    z51_m6_assign(r, pn, binary(r, '+', pn, z51_num(r, esize * s->step, Z51_T_WORD), pn->type));
    if (s->var2) {
        Z51Node *p2 = var_node(r, s->var2);
        z51_m6_assign(r, p2, binary(r, '+', p2,
                                    z51_num(r, z51_size_of(r, s->e4->type) * s->step, Z51_T_WORD),
                                    p2->type));
    }
    if (s->idx) {
        Z51Node *in = var_node(r, s->idx);
        z51_m6_assign(r, in, binary(r, '+', in, z51_num(r, 1, s->idx->type), s->idx->type));
    }
    if (!cnt) {
        EMIT(r, "jmp %s", top);
    } else if (!z51_word_like(r, cnt->type)) {
        EMIT(r, "dec %s", cnt->label), z51_m6_branch(r, "ne", top);
    } else {
        const char *low = z51_new_label(r);
        EMIT(r, "lda %s", cnt->label), EMIT(r, "bne %s", low), EMIT(r, "dec %s+1", cnt->label);
        z51_label(r, low);
        EMIT(r, "dec %s", cnt->label);
        EMIT(r, "lda %s", cnt->label), EMIT(r, "ora %s+1", cnt->label);
        z51_m6_branch(r, "ne", top);
    }
    z51_label(r, end);
}

/* when: the value once in a temporary, compared with each case's values and ranges */
Z51Node *z51_m6_hold(Z51 *r, Z51Node *e)
{
    int t = e->type;
    Z51M6Op tmp = z51_m6_temp(r, 2);
    Z51Node *v = z51_alloc(r, sizeof *v);
    if (z51_word_like(r, t)) {
        z51_m6_word_to(r, e, &tmp);
    } else {
        z51_m6_byte(r, e), EMIT(r, "sta %s", z51_m6_text(r, &tmp, 0));
    }
    v->kind = Z51_N_NAME, v->type = t, v->checked = true;
    v->sym = z51_alloc(r, sizeof *v->sym);
    v->sym->kind = Z51_S_VAR, v->sym->type = t, v->sym->label = tmp.base;
    if (tmp.value) {
        v->sym->label = z51_strf(r, "%s+%d", tmp.base, (int)tmp.value);
    }
    return v;
}

void z51_m6_match(Z51 *r, Z51Node *v, Z51Node **los, Z51Node **his, int n, const char *to)
{
    for (int k = 0; k < n; k++) {
        if (!his[k]) {
            z51_m6_cond(r, binary(r, Z51_OP_EQ, v, los[k], Z51_T_BOOL), to, true);
            continue;
        }
        const char *next = z51_new_label(r);
        z51_m6_cond(r, binary(r, '<', v, los[k], Z51_T_BOOL), next, true);
        z51_m6_cond(r, binary(r, Z51_OP_LE, v, his[k], Z51_T_BOOL), to, true);
        z51_label(r, next);
    }
}

static void when(Z51 *r, Z51Stmt *s)
{
    Z51Node *v = z51_m6_hold(r, s->e);
    const char *els = z51_new_label(r), *end = z51_new_label(r);
    const char **lc = z51_alloc(r, sizeof(char *) * (size_t)(s->ncases ? s->ncases : 1));
    for (int i = 0; i < s->ncases; i++) {
        lc[i] = z51_new_label(r);
        z51_m6_match(r, v, s->cases[i].lo, s->cases[i].hi, s->cases[i].n, lc[i]);
    }
    z51_m6_free(r, 2);
    EMIT(r, "jmp %s", s->els ? els : end);
    for (int i = 0; i < s->ncases; i++) {
        z51_label(r, lc[i]);
        if (s->cases[i].body->kind == Z51_ST_BLOCK) {
            z51_m6_block(r, s->cases[i].body);
        } else {
            stmt(r, s->cases[i].body);
        }
        if (!z51_ends_flow(s->cases[i].body)) {
            EMIT(r, "jmp %s", end);
        }
    }
    if (s->els) {
        z51_label(r, els);
        if (s->els->kind == Z51_ST_BLOCK) {
            z51_m6_block(r, s->els);
        } else {
            stmt(r, s->els);
        }
    }
    z51_label(r, end);
}

/* ---------------------------------------------------------------- statements */

/* A result from A (a word's high byte in X) into the function's register or flag (a bool's 0
 * or 1: cmp #1 sets carry and Z when it is 1) */
static void result_to(Z51 *r)
{
    switch (r->inl ? Z51_R_A : r->cur->rreg) {
    case Z51_R_X: EMIT(r, "tax"); break;
    case Z51_R_Y: EMIT(r, "tay"); break;
    case Z51_F_CARRY:
    case Z51_F_ZERO: EMIT(r, "cmp #1"); break;
    default: break;
    }
}

/* RTS: marked when the function's result is a flag (the peephole keeps the flags for it) */
static void rts(Z51 *r)
{
    bool flag = r->cur->rreg == Z51_F_CARRY || r->cur->rreg == Z51_F_ZERO;
    EMIT(r, flag ? "rts" Z51_M6_FLAGS : "rts");
}

static void fn_exit(Z51 *r)
{
    if (r->inl) {
        EMIT(r, "jmp %s", r->inl_end);
    } else if (r->cur->interrupt) {
        EMIT(r, "jmp %s.@exit", r->cur->s->label);
    } else {
        rts(r);
    }
}

/* An asm block's lines (n from the source's line `first`); a call into a bank (the check wrote
 * @far.f) through the trampoline of the code's context (the SNES's a JSL, D-141) */
static void asm_lines(Z51 *r, char **lines, int n, int first)
{
    z51_out_line(r, Z51_MARK_ASM);
    for (int i = 0; i < n; i++) {
        r->at = z51_unit_pos(r, r->unit, first + i);
        const char *far = lines[i] ? strstr(lines[i], "@far.") : NULL;
        size_t len = far ? strcspn(far + 5, " \t,;)") : 0;
        bool done = false;
        for (int k = 0; far && !done && k < r->nfns; k++) {
            const char *label = r->fns[k]->s->label;
            if (strlen(label) == len && !strncmp(far + 5, label, len)) {
                char *l = z51_strf(r, "%.*s%s%s", (int)(far - lines[i]), lines[i],
                                   z51_m6_far_label(r, r->fns[k]), far + 5 + len);
                char *jsr = z51_banks_apart(r) ? strstr(l, "jsr") : NULL;
                if (jsr) {
                    jsr[2] = 'l';
                }
                z51_out_line(r, l);
                done = true;
            }
        }
        if (lines[i] && !done) {
            z51_out_line(r, lines[i]);
        }
    }
    r->at = (Z51SourcePos){ -1, 0, 0 };
    z51_out_line(r, Z51_MARK_ASM_END);
}

static void stmt(Z51 *r, Z51Stmt *s)
{
    if (s->kind != Z51_ST_BLOCK) {
        z51_at_line(r, s->line);
    }
    r->m6_tmp = r->m6_tmp_base;   /* (an inline fn's body: above its caller's expression's) */
    switch (s->kind) {
    case Z51_ST_VAR:
        if (s->e) {
            z51_m6_assign(r, var_node(r, s->var), s->e);
        }
        return;
    case Z51_ST_ASSIGN: z51_m6_assign(r, s->target, s->e); return;
    case Z51_ST_INC:
    case Z51_ST_DEC: {
        Z51Node *t = s->target;
        Z51M6Op o;
        bool inc = s->kind == Z51_ST_INC;
        z51_m6_place(r, t, &o, false);
        if (o.kind == Z51_M6_PTR) {   /* through a pointer: read, added to, written */
            int n = z51_is_far(r, t->type) ? 2 : z51_size_of(r, t->type);   /* (its bank kept) */
            EMIT(r, inc ? "clc" : "sec");
            for (int k = 0; k < n; k++) {
                z51_m6_use(r, "lda", &o, k);
                EMIT(r, "%s #%d", inc ? "adc" : "sbc", k ? 0 : 1);
                z51_m6_use(r, "sta", &o, k);
            }
            return;
        }
        if (o.kind == Z51_M6_MEMX && o.x) {
            EMIT(r, "ldx %s", o.x);
        }
        if (z51_byte_like(r, t->type)) {
            EMIT(r, "%s %s", inc ? "inc" : "dec", z51_m6_text(r, &o, 0));
        } else if (inc) {
            const char *done = z51_new_label(r);
            EMIT(r, "inc %s", z51_m6_text(r, &o, 0)), EMIT(r, "bne %s", done);
            EMIT(r, "inc %s", z51_m6_text(r, &o, 1));
            z51_label(r, done);
        } else {
            const char *low = z51_new_label(r);
            EMIT(r, "lda %s", z51_m6_text(r, &o, 0)), EMIT(r, "bne %s", low);
            EMIT(r, "dec %s", z51_m6_text(r, &o, 1));
            z51_label(r, low);
            EMIT(r, "dec %s", z51_m6_text(r, &o, 0));
        }
        return;
    }
    case Z51_ST_SWAP:
        for (int i = 0; i < s->n; i++) {
            z51_m6_value(r, s->values[i]);   /* (a far pointer's in A, X and Y) */
            if (z51_is_far(r, s->values[i]->type)) {
                EMIT(r, "phy");
            }
            if (z51_size_of(r, s->values[i]->type) >= 2) {
                EMIT(r, "pha"), EMIT(r, "txa");
            }
            EMIT(r, "pha");
        }
        for (int i = s->n - 1; i >= 0; i--) {
            Z51Node *t = s->targets[i];
            Z51M6Op o;
            int n = z51_size_of(r, t->type);
            z51_m6_place(r, t, &o, false);
            EMIT(r, "pla");
            z51_m6_use(r, "sta", &o, n >= 2 ? 1 : 0);
            if (n >= 2) {
                EMIT(r, "pla"), z51_m6_use(r, "sta", &o, 0);
            }
            if (n == 3) {
                EMIT(r, "pla"), z51_m6_use(r, "sta", &o, 2);
            }
        }
        return;
    case Z51_ST_EXPR: z51_m6_call(r, s->e); return;
    case Z51_ST_IF:
    case Z51_ST_WHILE:
    case Z51_ST_LOOP:
    case Z51_ST_DO:
    case Z51_ST_BREAK:
    case Z51_ST_CONTINUE:
    case Z51_ST_FALL: z51_flow(r, &FLOW, s); return;
    case Z51_ST_FOR: for_loop(r, s); return;
    case Z51_ST_FORIN: for_in(r, s); return;
    case Z51_ST_REPEAT: repeat_loop(r, s); return;
    case Z51_ST_WHEN: when(r, s); return;
    case Z51_ST_RETURN:
        if (s->e) {
            z51_m6_value(r, s->e);
            result_to(r);
        }
        fn_exit(r);
        return;
    case Z51_ST_ASM:
        asm_lines(r, s->asm_lines, s->nasm, s->text_line);
        r->last_comment = (Z51SourcePos){ -1, 0, 0 };
        return;
    case Z51_ST_BLOCK: z51_m6_block(r, s); return;
    }
}

void z51_m6_block(Z51 *r, Z51Stmt *b)
{
    if (b->kind != Z51_ST_BLOCK) {
        stmt(r, b);
        return;
    }
    for (Z51Stmt *s = b->first; s; s = s->next) {
        stmt(r, s);
    }
}

/* ---------------------------------------------------------------- functions */

/* A register (A, X, Y, AX, AXY) stored into v */
static void store_reg(Z51 *r, int reg, const Z51Sym *v)
{
    static const struct {
        int reg;
        const char *st[3];
    } STORES[] = { { Z51_R_A, { "sta" } },
                   { Z51_R_X, { "stx" } },
                   { Z51_R_Y, { "sty" } },
                   { Z51_R_AX, { "sta", "stx" } },
                   { Z51_R_AXY, { "sta", "stx", "sty" } } };
    for (size_t k = 0; k < CORE_ARRAY_COUNT(STORES); k++) {
        for (int b = 0; reg == STORES[k].reg && b < 3 && STORES[k].st[b]; b++) {
            EMIT(r, b ? "%s %s+%d" : "%s %s", STORES[k].st[b], v->label, b);
        }
    }
}

/* f.@via: where a call through a pointer comes in, the parameters in its signature's registers
 * (z51_m6_sig_regs); those f takes in memory stored there, then on into f */
static void via_entry(Z51 *r, Z51Fn *f)
{
    Z51Fn *sg = z51_sig_fn(r, f->sig_type, f->addr_line, f->addr_col);
    z51_label(r, z51_strf(r, "%s.@via", f->s->label));
    for (int i = 0; i < f->nparams; i++) {
        if (!f->params[i].reg) {
            store_reg(r, sg->params[i].reg, f->params[i].var);
        }
    }
}

void z51_m6_fn(Z51 *r, Z51Fn *f)
{
    r->cur = f, r->unit = f->unit, r->ctx_bank = z51_fn_bank(f);
    r->last_comment = (Z51SourcePos){ -1, 0, 0 };
    r->m6_tmp = r->m6_tmp_base = 0;
    for (int i = 0; i < f->nasm_refs; i++) {
        f->asm_refs[i]->needed = true;
    }
    z51_out_line(r, "");
    z51_at_line(r, f->s->line);
    if (z51_m6_via(r, f)) {
        via_entry(r, f);
    }
    z51_label(r, f->s->label);
    if (f->is_asm) {
        asm_lines(r, f->asm_lines, f->nasm, f->asm_line);
        z51_label(r, z51_strf(r, "%s.@end", f->s->label));
        return;
    }
    if (f->interrupt) {   /* it keeps A, X and Y; the runtime's @r0-@r7 when its code uses them
                             (the lines marked Z51_M6_KEEP, dropped by z51_m6_peephole if not);
                             the 65816's whole, 16 bits at a time, its code's 8 bits after */
        if (r->profile->cpu == Z51_CPU_65816) {
            EMIT(r, "rep #0x30"), EMIT(r, "pha"), EMIT(r, "phx"), EMIT(r, "phy");
            for (int k = 0; k < 8; k += 2) {
                EMIT(r, "lda @r%d" Z51_M6_KEEP, k), EMIT(r, "pha" Z51_M6_KEEP);
            }
            EMIT(r, "sep #0x30");
            if (r->banks) {   /* (it comes in any bank's code: bank 0's data, D-141) */
                EMIT(r, "phb"), EMIT(r, "phk"), EMIT(r, "plb");
            }
        } else {
            EMIT(r, "pha"), EMIT(r, "txa"), EMIT(r, "pha"), EMIT(r, "tya"), EMIT(r, "pha");
            for (int k = 0; k < 8; k++) {
                EMIT(r, "lda @r%d" Z51_M6_KEEP, k), EMIT(r, "pha" Z51_M6_KEEP);
            }
        }
    }
    for (int i = 0; i < f->nparams; i++) {   /* the registers' parameters into their places */
        store_reg(r, f->params[i].reg, f->params[i].var);
    }
    z51_m6_block(r, f->body);
    if (!z51_ends_flow(f->body)) {
        z51_at_line(r, f->body->end_line);
        if (!f->interrupt) {
            rts(r);
        }
    }
    if (f->interrupt) {
        z51_label(r, z51_strf(r, "%s.@exit", f->s->label));
        if (r->profile->cpu == Z51_CPU_65816) {   /* (then the assembler's widths 8 bits again:
                                                     RTI gave back the status) */
            if (r->banks) {
                EMIT(r, "plb");
            }
            EMIT(r, "rep #0x30");
            for (int k = 6; k >= 0; k -= 2) {
                EMIT(r, "pla" Z51_M6_KEEP), EMIT(r, "sta @r%d" Z51_M6_KEEP, k);
            }
            EMIT(r, "ply"), EMIT(r, "plx"), EMIT(r, "pla"), EMIT(r, "rti");
            EMIT(r, "a8"), EMIT(r, "i8");
        } else {
            for (int k = 7; k >= 0; k--) {
                EMIT(r, "pla" Z51_M6_KEEP), EMIT(r, "sta @r%d" Z51_M6_KEEP, k);
            }
            EMIT(r, "pla"), EMIT(r, "tay"), EMIT(r, "pla"), EMIT(r, "tax"), EMIT(r, "pla");
            EMIT(r, "rti");
        }
    }
    r->at = (Z51SourcePos){ -1, 0, 0 };
    z51_label(r, z51_strf(r, "%s.@end", f->s->label));
}
