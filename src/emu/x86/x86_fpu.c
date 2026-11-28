/*
 * emu/x86/x86_fpu.c - The 387 beside the 386 (07 §2, D-015): its
 * registers, stack, tags, control and status words, and every instruction
 * of D8-DF, on the arithmetic of x86_float.c.
 *
 * An ESC instruction comes here with its uop (opcode, ModR/M fields) and
 * its memory operand's offset. Arithmetic forms are rows of tables by
 * opcode and reg field; the D9, DB, DE and DF register forms with fixed
 * meanings are a table by their second byte. Exceptions set the status
 * word; an unmasked one sets ES and B and asserts FERR, which a PC wires
 * to IRQ 13; unmasked invalid, denormal and zero-divide leave the
 * destination as it was. Stack overflow and underflow are invalid with
 * SF (C1 telling which); masked, they give the indefinite NaN.
 *
 * Cycles: the 387's typical counts per instruction (A-02), charged on top
 * of the opcode map's.
 */
#include "emu/x86/x86_internal.h"

#include <string.h>

/* Status word. */
#define SW_EXCEPTIONS 0x003Fu
#define SW_SF  0x0040u
#define SW_ES  0x0080u
#define SW_C0  0x0100u
#define SW_C1  0x0200u
#define SW_C2  0x0400u
#define SW_TOP 0x3800u
#define SW_C3  0x4000u
#define SW_B   0x8000u
#define SW_CC  (SW_C0 | SW_C1 | SW_C2 | SW_C3)

/* Tags. */
enum { TAG_VALID, TAG_ZERO, TAG_SPECIAL, TAG_EMPTY };

/* What an executing instruction works with. */
typedef struct Op {
    X86Cpu      *c;
    const X86Uop *u;
    uint32_t     ea;      /* the memory operand's offset */
    X86FloatEnv  env;
} Op;

typedef void (*FpuFn)(Op *o);

/* ---- The stack ------------------------------------------------------------------ */

static X86FpuState *fpu(Op *o)
{
    return &o->c->s.fpu;
}

static unsigned top(const X86FpuState *f)
{
    return (f->status >> 11) & 7;
}

static void set_top(X86FpuState *f, unsigned t)
{
    f->status = (uint16_t)((f->status & ~SW_TOP) | (t & 7) << 11);
}

static unsigned phys(const X86FpuState *f, unsigned i)
{
    return (top(f) + i) & 7;
}

static unsigned tag(const X86FpuState *f, unsigned p)
{
    return (f->tag >> (p * 2)) & 3;
}

static void set_tag(X86FpuState *f, unsigned p, unsigned t)
{
    f->tag = (uint16_t)((f->tag & ~(3u << (p * 2))) | t << (p * 2));
}

static unsigned tag_for(X86F80 v)
{
    switch (x86_f80_class(v)) {
    case X86_FC_NORMAL: return TAG_VALID;
    case X86_FC_ZERO:   return TAG_ZERO;
    default:            return TAG_SPECIAL;
    }
}

static bool empty(Op *o, unsigned i)
{
    return tag(fpu(o), phys(fpu(o), i)) == TAG_EMPTY;
}

static X86F80 st(Op *o, unsigned i)
{
    return fpu(o)->st[phys(fpu(o), i)];
}

static void set_st(Op *o, unsigned i, X86F80 v)
{
    unsigned p = phys(fpu(o), i);
    fpu(o)->st[p] = v;
    set_tag(fpu(o), p, tag_for(v));
}

static void set_cc(Op *o, uint16_t bits)
{
    fpu(o)->status = (uint16_t)((fpu(o)->status & ~SW_CC) | bits);
}

/* A stack fault: invalid with SF, C1 = 1 for an overflow. */
static void stack_fault(Op *o, bool overflow)
{
    o->env.flags |= X86_FE_INVALID;
    fpu(o)->status |= SW_SF;
    set_cc(o, overflow ? SW_C1 : 0);
}

/* True when the program may go on (masked invalid). */
static bool masked_invalid(Op *o)
{
    return (o->env.masks & X86_FE_INVALID) != 0;
}

/* Checks that registers ST(i) for each i < n of `which` are not empty: an
 * underflow otherwise; false when the instruction must not go on. */
static bool need(Op *o, unsigned a, unsigned b)
{
    if (empty(o, a) || (b != 8 && empty(o, b))) {
        stack_fault(o, false);
        return false;
    }
    return true;
}

static void push(Op *o, X86F80 v)
{
    X86FpuState *f = fpu(o);
    unsigned t = (top(f) - 1) & 7;
    if (tag(f, t) != TAG_EMPTY) {
        stack_fault(o, true);
        if (!masked_invalid(o)) {
            return;
        }
        v = x86_f80_indefinite();
    }
    set_top(f, t);
    set_st(o, 0, v);
}

static void pop(Op *o)
{
    X86FpuState *f = fpu(o);
    set_tag(f, top(f), TAG_EMPTY);
    set_top(f, top(f) + 1);
}

/* Whether a result may be written: no unmasked invalid, denormal or
 * zero-divide was raised. */
static bool may_write(const Op *o)
{
    return !(o->env.flags & ~o->env.masks &
             (X86_FE_INVALID | X86_FE_DENORMAL | X86_FE_ZERO_DIVIDE));
}

/* An underflowed source: the indefinite when masked, else stop. */
static bool source(Op *o, unsigned i, X86F80 *v)
{
    if (empty(o, i)) {
        stack_fault(o, false);
        if (!masked_invalid(o)) {
            return false;
        }
        *v = x86_f80_indefinite();
        return true;
    }
    *v = st(o, i);
    return true;
}

/* ---- Memory ---------------------------------------------------------------------- */

static uint32_t read_mem(Op *o, uint32_t delta, unsigned size)
{
    return x86_read(o->c, o->u->seg, (o->ea + delta) & o->u->amask, size);
}

static void write_mem(Op *o, uint32_t delta, unsigned size, uint32_t v)
{
    x86_write(o->c, o->u->seg, (o->ea + delta) & o->u->amask, size, v);
}

static uint64_t read64(Op *o, uint32_t delta)
{
    return read_mem(o, delta, 4) | (uint64_t)read_mem(o, delta + 4, 4) << 32;
}

static void write64(Op *o, uint32_t delta, uint64_t v)
{
    write_mem(o, delta, 4, (uint32_t)v);
    write_mem(o, delta + 4, 4, (uint32_t)(v >> 32));
}

static X86F80 read80(Op *o, uint32_t delta)
{
    X86F80 v;
    v.sig = read64(o, delta);
    v.se = (uint16_t)read_mem(o, delta + 8, 2);
    return v;
}

static void write80(Op *o, uint32_t delta, X86F80 v)
{
    write64(o, delta, v.sig);
    write_mem(o, delta + 8, 2, v.se);
}

/* The memory operand of an arithmetic form: single, int32, double, int16. */
static X86F80 mem_operand(Op *o)
{
    switch (o->u->op) {
    case 0xD8: return x86_f80_from_f32(&o->env, read_mem(o, 0, 4));
    case 0xDA: return x86_f80_from_int((int32_t)read_mem(o, 0, 4));
    case 0xDC: return x86_f80_from_f64(&o->env, read64(o, 0));
    default:   return x86_f80_from_int((int16_t)read_mem(o, 0, 2));
    }
}

/* ---- Arithmetic ----------------------------------------------------------------------- */

enum { A_ADD, A_MUL, A_COM, A_COMP, A_SUB, A_SUBR, A_DIV, A_DIVR };

static X86F80 arith(X86FloatEnv *e, unsigned op, X86F80 a, X86F80 b)
{
    switch (op) {
    case A_ADD:  return x86_f80_add(e, a, b);
    case A_MUL:  return x86_f80_mul(e, a, b);
    case A_SUB:  return x86_f80_sub(e, a, b);
    case A_SUBR: return x86_f80_sub(e, b, a);
    case A_DIV:  return x86_f80_div(e, a, b);
    default:     return x86_f80_div(e, b, a);
    }
}

static void compare(Op *o, X86F80 a, X86F80 b, bool quiet)
{
    static const uint16_t CC[4] = { SW_C0, SW_C3, 0, SW_C0 | SW_C2 | SW_C3 };
    unsigned r = x86_f80_compare(&o->env, a, b, quiet);
    set_cc(o, CC[r]);
}

/* D8, DA, DC, DE with a memory operand: ST(0) op= operand. */
static void arith_mem(Op *o)
{
    unsigned op = o->u->reg;
    X86F80 a, b;
    if (!source(o, 0, &a)) {
        return;
    }
    b = mem_operand(o);
    if (op == A_COM || op == A_COMP) {
        compare(o, a, b, false);
        if (op == A_COMP && may_write(o)) {
            pop(o);
        }
        return;
    }
    a = arith(&o->env, op, a, b);
    if (may_write(o)) {
        set_st(o, 0, a);
    }
}

/* D8 register forms: ST(0) op= ST(i). DC and DE: ST(i) op= ST(0), with
 * SUB/SUBR and DIV/DIVR the other way round, DE popping. */
static void arith_reg(Op *o)
{
    unsigned op = o->u->reg, i = o->u->rm, dest = 0;
    bool to_i = o->u->op != 0xD8;
    X86F80 a, b, r;
    if (to_i && (op == A_SUB || op == A_SUBR || op == A_DIV || op == A_DIVR)) {
        op ^= 1;
    }
    if (!source(o, 0, &a) || !source(o, i, &b)) {
        return;
    }
    if (op == A_COM || op == A_COMP) {
        compare(o, a, b, false);
        if ((op == A_COMP || o->u->op == 0xDE) && may_write(o)) {
            pop(o);
        }
        return;
    }
    if (to_i) {
        X86F80 t = a;
        a = b;
        b = t;
        dest = i;
    }
    r = arith(&o->env, op, a, b);
    if (!may_write(o)) {
        return;   /* unmasked: nothing written, nothing popped */
    }
    set_st(o, dest, r);
    if (o->u->op == 0xDE) {
        pop(o);
    }
}

/* ---- Loads and stores ---------------------------------------------------------------- */

static void fld_mem(Op *o)
{
    X86F80 v;
    switch (o->u->op) {
    case 0xD9: v = x86_f80_from_f32(&o->env, read_mem(o, 0, 4)); break;
    case 0xDD: v = x86_f80_from_f64(&o->env, read64(o, 0)); break;
    case 0xDB:
        if (o->u->reg == 5) {
            v = read80(o, 0);   /* as stored: nothing raised */
        } else {
            v = x86_f80_from_int((int32_t)read_mem(o, 0, 4));
        }
        break;
    default:   /* DF: int16, int64 (5), BCD (4) */
        if (o->u->reg == 0) {
            v = x86_f80_from_int((int16_t)read_mem(o, 0, 2));
        } else if (o->u->reg == 5) {
            v = x86_f80_from_int((int64_t)read64(o, 0));
        } else {
            uint8_t bcd[10];
            unsigned k;
            for (k = 0; k < 10; k++) {
                bcd[k] = (uint8_t)read_mem(o, k, 1);
            }
            v = x86_f80_from_bcd(bcd);
        }
        break;
    }
    if (may_write(o)) {
        push(o, v);
    }
}

/* FST, FSTP, FIST, FISTP, FBSTP to memory; reg 3 and 7 and FBSTP pop. */
static void fst_mem(Op *o)
{
    unsigned reg = o->u->reg;
    bool popping = reg == 3 || reg == 7 || (o->u->op == 0xDF && reg == 6);
    X86F80 v;
    if (!source(o, 0, &v)) {
        return;
    }
    switch (o->u->op) {
    case 0xD9: {
        uint32_t r = x86_f80_to_f32(&o->env, v);
        if (may_write(o)) {
            write_mem(o, 0, 4, r);
        }
        break;
    }
    case 0xDD: {
        uint64_t r = x86_f80_to_f64(&o->env, v);
        if (may_write(o)) {
            write64(o, 0, r);
        }
        break;
    }
    case 0xDB:
        if (reg == 7) {
            write80(o, 0, v);
        } else {
            int64_t r = x86_f80_to_int(&o->env, v, 32, false);
            if (may_write(o)) {
                write_mem(o, 0, 4, (uint32_t)r);
            }
        }
        break;
    default:   /* DF */
        if (reg == 6) {
            uint8_t bcd[10];
            unsigned k;
            x86_f80_to_bcd(&o->env, v, bcd);
            if (may_write(o)) {
                for (k = 0; k < 10; k++) {
                    write_mem(o, k, 1, bcd[k]);
                }
            }
        } else if (reg == 7) {
            int64_t r = x86_f80_to_int(&o->env, v, 64, false);
            if (may_write(o)) {
                write64(o, 0, (uint64_t)r);
            }
        } else {
            int64_t r = x86_f80_to_int(&o->env, v, 16, false);
            if (may_write(o)) {
                write_mem(o, 0, 2, (uint32_t)r);
            }
        }
        break;
    }
    if (popping && may_write(o)) {
        pop(o);
    }
}

static void fld_reg(Op *o)
{
    X86F80 v;
    if (source(o, o->u->rm, &v)) {
        push(o, v);
    }
}

static void fxch(Op *o)
{
    X86F80 a, b;
    if (!source(o, 0, &a) || !source(o, o->u->rm, &b)) {
        return;
    }
    set_st(o, 0, b);
    set_st(o, o->u->rm, a);
}

/* FST and FSTP ST(i) (DD D0, D8; D9 D8 is FSTP too). */
static void fst_reg(Op *o)
{
    X86F80 v;
    if (!source(o, 0, &v)) {
        return;
    }
    set_st(o, o->u->rm, v);
    if (o->u->reg == 3) {
        pop(o);
    }
}

static void ffree(Op *o)
{
    set_tag(fpu(o), phys(fpu(o), o->u->rm), TAG_EMPTY);
}

static void fucom(Op *o)
{
    X86F80 a, b;
    if (!source(o, 0, &a) || !source(o, o->u->rm, &b)) {
        return;
    }
    compare(o, a, b, true);
    if (o->u->reg == 5 && may_write(o)) {
        pop(o);
    }
}

/* DA E9 FUCOMPP, DE D9 FCOMPP. */
static void compare_pop2(Op *o)
{
    X86F80 a, b;
    if (!source(o, 0, &a) || !source(o, 1, &b)) {
        return;
    }
    compare(o, a, b, o->u->op == 0xDA);
    if (may_write(o)) {
        pop(o);
        pop(o);
    }
}

/* ---- D9 E0-FF and the others with fixed meanings ----------------------------------- */

static void fchs(Op *o)
{
    if (need(o, 0, 8) || masked_invalid(o)) {
        set_st(o, 0, empty(o, 0) ? x86_f80_indefinite() : x86_f80_neg(st(o, 0)));
        set_cc(o, 0);
    }
}

static void fabs_(Op *o)
{
    if (need(o, 0, 8) || masked_invalid(o)) {
        set_st(o, 0, empty(o, 0) ? x86_f80_indefinite() : x86_f80_abs(st(o, 0)));
        set_cc(o, 0);
    }
}

static void ftst(Op *o)
{
    X86F80 a;
    if (source(o, 0, &a)) {
        compare(o, a, x86_f80_zero(false), false);
    }
}

static void fxam(Op *o)
{
    static const uint16_t CC[6] = {   /* by X86FloatClass */
        0, SW_C0, SW_C2, SW_C2 | SW_C0, SW_C3, SW_C3 | SW_C2,
    };
    X86F80 a = st(o, 0);
    uint16_t sign = x86_f80_sign(a) ? SW_C1 : 0;
    if (empty(o, 0)) {
        set_cc(o, SW_C3 | SW_C0 | sign);
        return;
    }
    set_cc(o, CC[x86_f80_class(a)] | sign);
}

static void fld_constant(Op *o)
{
    push(o, x86_f80_constant(&o->env, o->u->rm));
}

/* One operand replaced in ST(0): F2XM1, FSQRT, FRNDINT. */
static void unary(Op *o, X86F80 (*fn)(X86FloatEnv *, X86F80))
{
    X86F80 a, r;
    if (!source(o, 0, &a)) {
        return;
    }
    r = fn(&o->env, a);
    if (may_write(o)) {
        set_st(o, 0, r);
    }
}

static void f2xm1(Op *o)
{
    unary(o, x86_f80_2xm1);
}

static void fsqrt(Op *o)
{
    unary(o, x86_f80_sqrt);
}

static void frndint(Op *o)
{
    unary(o, x86_f80_round_int);
}

/* ST(1) = fn(ST(1), ST(0)), then a pop: FYL2X, FYL2XP1, FPATAN. */
static void binary_pop(Op *o, X86F80 (*fn)(X86FloatEnv *, X86F80, X86F80))
{
    X86F80 x, y, r;
    if (!source(o, 0, &x) || !source(o, 1, &y)) {
        return;
    }
    r = fn(&o->env, y, x);
    if (may_write(o)) {
        set_st(o, 1, r);
        pop(o);
    }
}

static void fyl2x(Op *o)
{
    binary_pop(o, x86_f80_yl2x);
}

static void fyl2xp1(Op *o)
{
    binary_pop(o, x86_f80_yl2xp1);
}

static void fpatan(Op *o)
{
    binary_pop(o, x86_f80_atan2);
}

static void fscale(Op *o)
{
    X86F80 a, b, r;
    if (!source(o, 0, &a) || !source(o, 1, &b)) {
        return;
    }
    r = x86_f80_scale(&o->env, a, b);
    if (may_write(o)) {
        set_st(o, 0, r);
    }
}

static void fxtract(Op *o)
{
    X86F80 a, e, s;
    if (!source(o, 0, &a)) {
        return;
    }
    x86_f80_extract(&o->env, a, &e, &s);
    if (may_write(o)) {
        set_st(o, 0, e);
        push(o, s);
    }
}

static void fprem(Op *o)
{
    X86F80 a, b, r;
    bool done;
    unsigned q;
    if (!source(o, 0, &a) || !source(o, 1, &b)) {
        return;
    }
    r = x86_f80_rem(&o->env, a, b, o->u->rm == 5, &done, &q);
    if (!may_write(o)) {
        return;
    }
    set_st(o, 0, r);
    set_cc(o, done ? (uint16_t)((q & 4 ? SW_C0 : 0) | (q & 2 ? SW_C3 : 0) | (q & 1 ? SW_C1 : 0))
                   : SW_C2);
}

static void fptan(Op *o)
{
    X86F80 a, r;
    if (!source(o, 0, &a)) {
        return;
    }
    if (!x86_f80_tan(&o->env, a, &r)) {
        set_cc(o, SW_C2);   /* out of range: unchanged */
        return;
    }
    set_cc(o, 0);
    if (may_write(o)) {
        set_st(o, 0, r);
        push(o, x86_f80_one());
    }
}

static void trig(Op *o)
{
    X86F80 a, s, c;
    if (!source(o, 0, &a)) {
        return;
    }
    if (!x86_f80_sincos(&o->env, a, &s, &c)) {
        set_cc(o, SW_C2);
        return;
    }
    set_cc(o, 0);
    if (!may_write(o)) {
        return;
    }
    switch (o->u->rm) {
    case 3:  set_st(o, 0, s); push(o, c); break;   /* FSINCOS */
    case 6:  set_st(o, 0, s); break;               /* FSIN */
    default: set_st(o, 0, c); break;               /* FCOS */
    }
}

static void fdecstp(Op *o)
{
    set_top(fpu(o), top(fpu(o)) - 1);
    set_cc(o, 0);
}

static void fincstp(Op *o)
{
    set_top(fpu(o), top(fpu(o)) + 1);
    set_cc(o, 0);
}

static void fnop(Op *o)
{
    CORE_UNUSED(o);
}

/* ---- Control ----------------------------------------------------------------------- */

static void ferr(X86Cpu *c, bool on)
{
    if (c->host.ferr != NULL) {
        c->host.ferr(c->host.user, on);
    }
}

void x86_fpu_init_state(X86Cpu *c)
{
    X86FpuState *f = &c->s.fpu;
    bool was = (f->status & SW_ES) != 0;
    f->control = 0x037F;
    f->status = 0;
    f->tag = 0xFFFF;
    f->opcode = 0;
    f->ip = f->dp = 0;
    f->cs = f->ds = 0;
    if (was) {
        ferr(c, false);
    }
}

static void fninit(Op *o)
{
    x86_fpu_init_state(o->c);
}

static void fnclex(Op *o)
{
    bool was = (fpu(o)->status & SW_ES) != 0;
    fpu(o)->status &= (uint16_t)~(SW_EXCEPTIONS | SW_SF | SW_ES | SW_B);
    if (was) {
        ferr(o->c, false);
    }
}

static void fldcw(Op *o)
{
    fpu(o)->control = (uint16_t)(read_mem(o, 0, 2) | 0x0040);
}

static void fnstcw(Op *o)
{
    write_mem(o, 0, 2, fpu(o)->control);
}

static void fnstsw(Op *o)
{
    write_mem(o, 0, 2, fpu(o)->status);
}

static void fnstsw_ax(Op *o)
{
    x86_reg_set(o->c, X86_EAX, 2, fpu(o)->status);
}

static void nothing(Op *o)   /* FENI, FDISI, FSETPM: no effect on a 387 */
{
    CORE_UNUSED(o);
}

/* The environment's layout: 14 bytes (16-bit) or 28 (32-bit operands);
 * real and V86 mode keep 20-bit linear instruction and operand addresses. */
static unsigned env_size(const Op *o)
{
    return (o->u->flags & X86_UOP_OP32) ? 28 : 14;
}

static void store_env(Op *o)
{
    X86FpuState *f = fpu(o);
    unsigned w = (o->u->flags & X86_UOP_OP32) ? 4 : 2;
    write_mem(o, 0 * w, w, f->control);
    write_mem(o, 1 * w, w, f->status);
    write_mem(o, 2 * w, w, f->tag);
    if (o->c->mode == X86_MODE_PROTECTED) {
        write_mem(o, 3 * w, w, f->ip);
        write_mem(o, 4 * w, w, w == 4 ? (uint32_t)f->opcode << 16 | f->cs : f->cs);
        write_mem(o, 5 * w, w, f->dp);
        write_mem(o, 6 * w, w, f->ds);
    } else {
        uint32_t ip = ((uint32_t)f->cs << 4) + f->ip, dp = ((uint32_t)f->ds << 4) + f->dp;
        write_mem(o, 3 * w, w, ip & 0xFFFF);
        write_mem(o, 4 * w, w, (ip >> 16) << 12 | f->opcode);
        write_mem(o, 5 * w, w, dp & 0xFFFF);
        write_mem(o, 6 * w, w, (dp >> 16) << 12);
    }
}

static void load_env(Op *o)
{
    X86FpuState *f = fpu(o);
    unsigned w = (o->u->flags & X86_UOP_OP32) ? 4 : 2;
    bool was = (f->status & SW_ES) != 0;
    f->control = (uint16_t)(read_mem(o, 0, 2) | 0x0040);
    f->status = (uint16_t)read_mem(o, w, 2);
    f->tag = (uint16_t)read_mem(o, 2 * w, 2);
    if (o->c->mode == X86_MODE_PROTECTED) {
        uint32_t cs = read_mem(o, 4 * w, w);
        f->ip = read_mem(o, 3 * w, w);
        f->cs = (uint16_t)cs;
        f->opcode = (uint16_t)(w == 4 ? (cs >> 16) & 0x7FF : 0);
        f->dp = read_mem(o, 5 * w, w);
        f->ds = (uint16_t)read_mem(o, 6 * w, 2);
    } else {
        uint32_t hi = read_mem(o, 4 * w, w);
        f->ip = (read_mem(o, 3 * w, 2) | (hi >> 12) << 16);
        f->cs = 0;
        f->opcode = (uint16_t)(hi & 0x7FF);
        f->dp = (read_mem(o, 5 * w, 2) | (read_mem(o, 6 * w, w) >> 12) << 16);
        f->ds = 0;
    }
    /* an unmasked exception pending in the loaded status asserts FERR */
    if ((f->status & SW_ES) != was) {
        ferr(o->c, (f->status & SW_ES) != 0);
    }
}

static void fldenv(Op *o)
{
    load_env(o);
}

static void fnstenv(Op *o)
{
    store_env(o);
    fpu(o)->control |= SW_EXCEPTIONS;   /* every exception masked afterwards */
}

static void fnsave(Op *o)
{
    unsigned i, at = env_size(o);
    store_env(o);
    for (i = 0; i < 8; i++) {
        write80(o, at + i * 10, st(o, i));
    }
    x86_fpu_init_state(o->c);
}

static void frstor(Op *o)
{
    unsigned i, at = env_size(o);
    X86F80 regs[8];
    for (i = 0; i < 8; i++) {
        regs[i] = read80(o, at + i * 10);
    }
    load_env(o);
    for (i = 0; i < 8; i++) {
        fpu(o)->st[phys(fpu(o), i)] = regs[i];   /* tags as loaded */
    }
}

/* ---- Tables ------------------------------------------------------------------------ */

/* What an instruction is: its handler, cycles, and whether it is a control
 * instruction (no FIP, no pending-error check). */
typedef struct Entry {
    FpuFn   fn;
    uint16_t cycles[X86_MODEL_COUNT];   /* a 387 beside a 386; inside a 486 */
    bool    control;
} Entry;

/* Add, multiply, compare (twice), subtract (twice), divide (twice). */
#define ARITH_ROW(fn, c1, c2, c3, c4, d1, d2, d3, d4) \
    { { fn, { c1, d1 }, false }, { fn, { c2, d2 }, false }, { fn, { c3, d3 }, false }, \
      { fn, { c3, d3 }, false }, { fn, { c1, d1 }, false }, { fn, { c1, d1 }, false }, \
      { fn, { c4, d4 }, false }, { fn, { c4, d4 }, false } }
#define E(fn, c3, c4, control) { fn, { c3, c4 }, control }
#define NONE { NULL, { 0, 0 }, false }

/* Memory forms, by opcode (D8-DF) and reg. */
static const Entry MEMORY[8][8] = {
    ARITH_ROW(arith_mem, 24, 27, 26, 89, 10, 11, 4, 73),                 /* D8 m32real */
    { E(fld_mem, 20, 3, false), NONE, E(fst_mem, 44, 7, false), E(fst_mem, 44, 7, false),
      E(fldenv, 71, 44, true), E(fldcw, 19, 4, true), E(fnstenv, 103, 67, true),
      E(fnstcw, 15, 3, true) },                                          /* D9 */
    ARITH_ROW(arith_mem, 57, 61, 56, 120, 22, 23, 16, 73),               /* DA m32int */
    { E(fld_mem, 45, 11, false), NONE, E(fst_mem, 79, 30, false), E(fst_mem, 79, 30, false),
      NONE, E(fld_mem, 44, 6, false), NONE, E(fst_mem, 53, 6, false) },  /* DB */
    ARITH_ROW(arith_mem, 29, 32, 31, 94, 10, 14, 4, 73),                 /* DC m64real */
    { E(fld_mem, 25, 3, false), NONE, E(fst_mem, 45, 8, false), E(fst_mem, 45, 8, false),
      E(frstor, 308, 131, true), NONE, E(fnsave, 375, 154, true),
      E(fnstsw, 15, 3, true) },                                          /* DD */
    ARITH_ROW(arith_mem, 71, 76, 71, 136, 24, 25, 16, 73),               /* DE m16int */
    { E(fld_mem, 61, 14, false), NONE, E(fst_mem, 82, 30, false), E(fst_mem, 82, 30, false),
      E(fld_mem, 266, 75, false), E(fld_mem, 56, 14, false), E(fst_mem, 512, 175, false),
      E(fst_mem, 80, 30, false) },                                       /* DF */
};

/* Register forms by opcode and reg (rm is ST(i)); NULL: look at FIXED. */
static const Entry REGISTER[8][8] = {
    ARITH_ROW(arith_reg, 23, 29, 24, 88, 10, 16, 4, 73),                 /* D8 */
    { E(fld_reg, 14, 4, false), E(fxch, 18, 4, false), NONE, E(fst_reg, 12, 3, false),
      NONE, NONE, NONE, NONE },                                          /* D9 */
    { NONE },                                                            /* DA: E9 */
    { NONE },                                                            /* DB: E0-E4 */
    ARITH_ROW(arith_reg, 23, 29, 24, 88, 10, 16, 4, 73),                 /* DC */
    { E(ffree, 18, 3, false), E(fxch, 18, 4, false), E(fst_reg, 11, 3, false),
      E(fst_reg, 12, 3, false), E(fucom, 24, 4, false), E(fucom, 26, 4, false), NONE,
      NONE },                                                            /* DD */
    ARITH_ROW(arith_reg, 26, 32, 26, 91, 10, 16, 5, 73),                 /* DE (pops) */
    { E(ffree, 18, 3, false), E(fxch, 18, 4, false), E(fst_reg, 11, 3, false),
      E(fst_reg, 12, 3, false), NONE, NONE, NONE, NONE },                /* DF */
};

/* Register forms with one meaning, by opcode (D9, DA, DB, DE, DF) and the
 * second byte's low six bits (E0-FF: 0x20-0x3F). */
typedef struct Fixed {
    uint8_t opcode;
    uint8_t modrm;
    Entry   e;
} Fixed;

static const Fixed FIXED[] = {
    { 0xD9, 0xD0, E(fnop, 12, 3, false) },     { 0xD9, 0xE0, E(fchs, 24, 6, false) },
    { 0xD9, 0xE1, E(fabs_, 22, 3, false) },    { 0xD9, 0xE4, E(ftst, 28, 4, false) },
    { 0xD9, 0xE5, E(fxam, 30, 8, false) },     { 0xD9, 0xE8, E(fld_constant, 24, 4, false) },
    { 0xD9, 0xE9, E(fld_constant, 40, 8, false) },
    { 0xD9, 0xEA, E(fld_constant, 40, 8, false) },
    { 0xD9, 0xEB, E(fld_constant, 40, 8, false) },
    { 0xD9, 0xEC, E(fld_constant, 41, 8, false) },
    { 0xD9, 0xED, E(fld_constant, 40, 8, false) },
    { 0xD9, 0xEE, E(fld_constant, 20, 4, false) },
    { 0xD9, 0xF0, E(f2xm1, 211, 242, false) }, { 0xD9, 0xF1, E(fyl2x, 120, 311, false) },
    { 0xD9, 0xF2, E(fptan, 191, 244, false) }, { 0xD9, 0xF3, E(fpatan, 314, 289, false) },
    { 0xD9, 0xF4, E(fxtract, 70, 19, false) }, { 0xD9, 0xF5, E(fprem, 95, 94, false) },
    { 0xD9, 0xF6, E(fdecstp, 22, 3, false) },  { 0xD9, 0xF7, E(fincstp, 21, 3, false) },
    { 0xD9, 0xF8, E(fprem, 74, 84, false) },   { 0xD9, 0xF9, E(fyl2xp1, 257, 313, false) },
    { 0xD9, 0xFA, E(fsqrt, 122, 85, false) },  { 0xD9, 0xFB, E(trig, 194, 241, false) },
    { 0xD9, 0xFC, E(frndint, 66, 29, false) }, { 0xD9, 0xFD, E(fscale, 67, 31, false) },
    { 0xD9, 0xFE, E(trig, 122, 241, false) },  { 0xD9, 0xFF, E(trig, 123, 241, false) },
    { 0xDA, 0xE9, E(compare_pop2, 26, 5, false) },
    { 0xDB, 0xE0, E(nothing, 2, 3, true) },    { 0xDB, 0xE1, E(nothing, 2, 3, true) },
    { 0xDB, 0xE2, E(fnclex, 11, 7, true) },    { 0xDB, 0xE3, E(fninit, 33, 17, true) },
    { 0xDB, 0xE4, E(nothing, 12, 3, true) },
    { 0xDE, 0xD9, E(compare_pop2, 26, 5, false) },
    { 0xDF, 0xE0, E(fnstsw_ax, 13, 3, true) },
};

static const Entry *entry_of(const X86Uop *u, bool mem)
{
    unsigned row = (unsigned)(u->op - 0xD8);
    unsigned modrm = 0xC0u | u->reg << 3 | u->rm;
    size_t i;
    if (mem) {
        return MEMORY[row][u->reg].fn != NULL ? &MEMORY[row][u->reg] : NULL;
    }
    if (REGISTER[row][u->reg].fn != NULL &&
        !(u->op == 0xDE && u->reg == 3) && !(u->op == 0xD9 && u->reg == 2)) {
        return &REGISTER[row][u->reg];
    }
    for (i = 0; i < CORE_ARRAY_COUNT(FIXED); i++) {
        if (FIXED[i].opcode == u->op && FIXED[i].modrm == modrm) {
            return &FIXED[i].e;
        }
    }
    return NULL;
}

bool x86_fpu_error_pending(const X86Cpu *c)
{
    return (c->s.cr[0] & X86_CR0_NE) && (c->s.fpu.status & SW_ES);
}

void x86_fpu_execute(X86Cpu *c, const X86Uop *u, uint32_t ea, bool mem)
{
    X86FpuState *f = &c->s.fpu;
    const Entry *e = entry_of(u, mem);
    uint16_t before;
    Op o;
    if (e == NULL) {
        return;   /* the 387 ignores the undefined encodings */
    }
    if (!e->control && x86_fpu_error_pending(c)) {
        x86_fault(c, X86_EXC_MF);   /* 486: the error pending, reported now */
    }
    o.c = c;
    o.u = u;
    o.ea = ea;
    x86_float_env(&o.env, f->control);
    c->budget -= e->cycles[c->decoder.model];
    if (!e->control) {
        f->ip = c->start_eip;
        f->cs = c->s.seg[X86_CS].selector;
        f->opcode = (uint16_t)(((u->op & 7) << 8) | (mem ? 0u : 0xC0u) | u->reg << 3 | u->rm);
        if (mem) {
            f->dp = ea;
            f->ds = c->s.seg[u->seg].selector;
        }
        if (!(f->status & SW_SF)) {
            f->status &= (uint16_t)~SW_C1;
        }
    }
    before = f->status;
    e->fn(&o);
    f->status |= o.env.flags & SW_EXCEPTIONS;
    if ((o.env.flags & X86_FE_PRECISION) && !(f->status & SW_SF & ~before)) {
        f->status = (uint16_t)((f->status & ~SW_C1) | (o.env.rounded_up ? SW_C1 : 0));
    }
    if ((o.env.flags & ~o.env.masks & SW_EXCEPTIONS) && !(f->status & SW_ES)) {
        f->status |= SW_ES | SW_B;
        if (!(c->s.cr[0] & X86_CR0_NE)) {
            ferr(c, true);   /* with NE (486) the next instruction raises #MF instead */
        }
    }
}
