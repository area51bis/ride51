/*
 * emu/x86/x86_exec.c - Instruction handlers and their choice.
 *
 * Each instruction family is written once, as an inline function taking the
 * operand size and whether the r/m operand is in memory. FAMILY() makes one
 * handler per size and form from it, so with those known at compile time
 * the compiler removes every test on them; the uop of an instruction points
 * at the right one (x86_uop_build, through OP_EXEC and GROUP_EXEC). Rare
 * instructions use GENERIC(), one handler that reads the size from the uop.
 *
 * When a handler runs, EIP already points after the instruction and its
 * cycles are charged; c->start_eip is the instruction's own address.
 *
 * Undefined flags (Intel's "undefined") follow one rule: logic and shifts
 * clear AF; multiplications set SF, ZF and PF from the low half of the
 * result and clear AF; divisions, BT* and the BCD adjustments leave the
 * flags they do not define unchanged.
 */
#include "emu/x86/x86_internal.h"

enum { ALU_ADD, ALU_OR, ALU_ADC, ALU_SBB, ALU_AND, ALU_SUB, ALU_XOR, ALU_CMP };

/* ---- Operands -------------------------------------------------------- */

CORE_FORCE_INLINE uint32_t ea(const X86Uop *u)
{
    return (*u->base + (*u->index << u->scale) + u->disp) & u->amask;
}

/* `ea` plus `delta` within the address size (the second word of a pointer). */
CORE_FORCE_INLINE uint32_t ea_plus(const X86Uop *u, uint32_t delta)
{
    return (ea(u) + delta) & u->amask;
}

CORE_FORCE_INLINE unsigned vsize(const X86Uop *u)
{
    return (u->flags & X86_UOP_OP32) ? 4 : 2;
}

CORE_FORCE_INLINE uint32_t load(const uint8_t *p, unsigned size)
{
    switch (size) {
    case 1:  return *p;
    case 2:  { uint16_t v; memcpy(&v, p, 2); return v; }
    default: { uint32_t v; memcpy(&v, p, 4); return v; }
    }
}

CORE_FORCE_INLINE void store(uint8_t *p, unsigned size, uint32_t v)
{
    switch (size) {
    case 1:  *p = (uint8_t)v; break;
    case 2:  { uint16_t w = (uint16_t)v; memcpy(p, &w, 2); break; }
    default: memcpy(p, &v, 4); break;
    }
}

CORE_FORCE_INLINE uint32_t rm_get(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    return mem ? x86_read(c, u->seg, ea(u), size) : x86_reg_get(c, u->rm, size);
}

CORE_FORCE_INLINE void rm_set(X86Cpu *c, const X86Uop *u, unsigned size, bool mem, uint32_t v)
{
    if (mem) {
        x86_write(c, u->seg, ea(u), size, v);
    } else {
        x86_reg_set(c, u->rm, size, v);
    }
}

/* Read-modify-write of the r/m operand: the address is computed and checked
 * once, and the operand is changed in place when its page allows it. */
typedef struct Rmw {
    uint8_t *host;     /* the operand in host memory, or NULL */
    uint32_t linear;
} Rmw;

CORE_FORCE_INLINE uint32_t rmw_get(X86Cpu *c, const X86Uop *u, unsigned size, bool mem,
                                   Rmw *at)
{
    uint32_t off;
    if (!mem) {
        return x86_reg_get(c, u->rm, size);
    }
    off = ea(u);
    x86_check_write(c, u->seg, off, size);
    at->linear = c->s.seg[u->seg].base + off;
    at->host = NULL;
    if (CORE_LIKELY((at->linear & X86_PAGE_MASK) <= X86_PAGE_SIZE - size)) {
        at->host = x86_page_write(c, at->linear);
        if (CORE_LIKELY(at->host != NULL)) {
            return load(at->host, size);
        }
    }
    return x86_linear_read(c, at->linear, size);
}

CORE_FORCE_INLINE void rmw_set(X86Cpu *c, const X86Uop *u, unsigned size, bool mem,
                               const Rmw *at, uint32_t v)
{
    if (!mem) {
        x86_reg_set(c, u->rm, size, v);
    } else if (CORE_LIKELY(at->host != NULL)) {
        store(at->host, size, v);
    } else {
        x86_linear_write(c, at->linear, size, v);
    }
}

/* Sets SF, ZF, PF from `result`, clears AF and sets CF and OF as given. */
static void flags_result(X86Cpu *c, unsigned size, uint32_t result, bool cf, bool of)
{
    uint32_t f;
    x86_flags_sync(c);
    f = c->s.eflags & ~X86_ARITH_FLAGS;
    result &= x86_mask(size);
    f |= cf ? X86_FLAG_CF : 0;
    f |= of ? X86_FLAG_OF : 0;
    f |= result == 0 ? X86_FLAG_ZF : 0;
    f |= (result & x86_sign(size)) ? X86_FLAG_SF : 0;
    f |= x86_parity[result & 0xFF] ? X86_FLAG_PF : 0;
    c->s.eflags = f;
}

/* Sets or clears one flag (all exact afterwards). */
static void flag_put(X86Cpu *c, uint32_t flag, bool on)
{
    x86_flags_sync(c);
    c->s.eflags = on ? c->s.eflags | flag : c->s.eflags & ~flag;
}

static uint32_t port_in(X86Cpu *c, uint32_t port, unsigned size)
{
    x86_check_io(c, port, size);
    if (CORE_UNLIKELY(c->watch_ports)) {
        x86_port_watched(c, port, size, false);
    }
    if (c->host.port_in == NULL) {
        return x86_mask(size);
    }
    return c->host.port_in(c->host.user, (uint16_t)port, size) & x86_mask(size);
}

static void port_out(X86Cpu *c, uint32_t port, unsigned size, uint32_t v)
{
    x86_check_io(c, port, size);
    if (CORE_UNLIKELY(c->watch_ports)) {
        x86_port_watched(c, port, size, true);
    }
    if (c->host.port_out != NULL) {
        c->host.port_out(c->host.user, (uint16_t)port, v & x86_mask(size), size);
    }
}

/* ---- Handler families -------------------------------------------------- */

typedef struct Family {
    X86Handler h[3][2];   /* [size 1, 2, 4][register, memory] */
} Family;

#define VARIANT(fam, impl, sz, mem) \
    static void fam##_##sz##mem(X86Cpu *c, const X86Uop *u) { impl(c, u, sz, mem); }

/* Specialized for every operand size and form. */
#define FAMILY(fam, impl)                                                       \
    VARIANT(fam, impl, 1, 0) VARIANT(fam, impl, 1, 1)                           \
    VARIANT(fam, impl, 2, 0) VARIANT(fam, impl, 2, 1)                           \
    VARIANT(fam, impl, 4, 0) VARIANT(fam, impl, 4, 1)                           \
    static const Family fam = { { { fam##_10, fam##_11 }, { fam##_20, fam##_21 },  \
                                  { fam##_40, fam##_41 } } };

/* Specialized for 16 and 32-bit operands only. */
#define FAMILY_V(fam, impl)                                                     \
    VARIANT(fam, impl, 2, 0) VARIANT(fam, impl, 2, 1)                           \
    VARIANT(fam, impl, 4, 0) VARIANT(fam, impl, 4, 1)                           \
    static const Family fam = { { { fam##_20, fam##_21 }, { fam##_20, fam##_21 },  \
                                  { fam##_40, fam##_41 } } };

/* One handler reading the size and form from the uop. */
#define GENERIC(fam, impl)                                                      \
    static void fam##_g(X86Cpu *c, const X86Uop *u)                             \
    {                                                                           \
        impl(c, u, u->size, (u->flags & X86_UOP_MEM) != 0);                     \
    }                                                                           \
    static const Family fam = { { { fam##_g, fam##_g }, { fam##_g, fam##_g },      \
                                  { fam##_g, fam##_g } } };

/* ---- Arithmetic ---------------------------------------------------------- */

CORE_FORCE_INLINE uint32_t alu(X86Cpu *c, unsigned op, unsigned size, uint32_t a, uint32_t b)
{
    uint32_t m = x86_mask(size);
    uint32_t r;
    unsigned carry;
    switch (op) {
    case ALU_ADD:
        r = (a + b) & m;
        x86_lazy_set(c, X86_LAZY_ADD, size, a, b, r);
        break;
    case ALU_ADC:
        carry = x86_flag_cf(c);
        r = (a + b + carry) & m;
        x86_lazy_set(c, X86_LAZY_ADC, size, a, b, r);
        c->lazy.carry_in = (uint8_t)carry;
        break;
    case ALU_SBB:
        carry = x86_flag_cf(c);
        r = (a - b - carry) & m;
        x86_lazy_set(c, X86_LAZY_SBB, size, a, b, r);
        c->lazy.carry_in = (uint8_t)carry;
        break;
    case ALU_SUB:
    case ALU_CMP:
        r = (a - b) & m;
        x86_lazy_set(c, X86_LAZY_SUB, size, a, b, r);
        break;
    case ALU_OR:
        r = a | b;
        x86_lazy_set(c, X86_LAZY_LOGIC, size, a, b, r);
        break;
    case ALU_AND:
        r = a & b;
        x86_lazy_set(c, X86_LAZY_LOGIC, size, a, b, r);
        break;
    default:
        r = a ^ b;
        x86_lazy_set(c, X86_LAZY_LOGIC, size, a, b, r);
        break;
    }
    return r;
}

/* r/m = r/m op value (CMP only compares). */
CORE_FORCE_INLINE void alu_rm(X86Cpu *c, const X86Uop *u, unsigned size, bool mem, unsigned op,
                              uint32_t value)
{
    if (op == ALU_CMP) {
        alu(c, op, size, rm_get(c, u, size, mem), value);
    } else {
        Rmw at;
        uint32_t a = rmw_get(c, u, size, mem, &at);
        rmw_set(c, u, size, mem, &at, alu(c, op, size, a, value));
    }
}

CORE_FORCE_INLINE void alu_eg(X86Cpu *c, const X86Uop *u, unsigned size, bool mem, unsigned op)
{
    alu_rm(c, u, size, mem, op, x86_reg_get(c, u->reg, size));
}

CORE_FORCE_INLINE void alu_ge(X86Cpu *c, const X86Uop *u, unsigned size, bool mem, unsigned op)
{
    uint32_t r = alu(c, op, size, x86_reg_get(c, u->reg, size), rm_get(c, u, size, mem));
    if (op != ALU_CMP) {
        x86_reg_set(c, u->reg, size, r);
    }
}

CORE_FORCE_INLINE void alu_ai(X86Cpu *c, const X86Uop *u, unsigned size, bool mem, unsigned op)
{
    uint32_t r = alu(c, op, size, x86_reg_get(c, X86_EAX, size), u->imm);
    CORE_UNUSED(mem);
    if (op != ALU_CMP) {
        x86_reg_set(c, X86_EAX, size, r);
    }
}

CORE_FORCE_INLINE void alu_ei(X86Cpu *c, const X86Uop *u, unsigned size, bool mem, unsigned op)
{
    alu_rm(c, u, size, mem, op, u->imm);
}

#define ALU_OPS(X) \
    X(add, ALU_ADD) X(or, ALU_OR) X(adc, ALU_ADC) X(sbb, ALU_SBB) \
    X(and, ALU_AND) X(sub, ALU_SUB) X(xor, ALU_XOR) X(cmp, ALU_CMP)

#define ALU_FAMILIES(name, OP)                                                          \
    CORE_FORCE_INLINE void i_##name##_eg(X86Cpu *c, const X86Uop *u, unsigned s, bool m) \
    { alu_eg(c, u, s, m, OP); }                                                         \
    CORE_FORCE_INLINE void i_##name##_ge(X86Cpu *c, const X86Uop *u, unsigned s, bool m) \
    { alu_ge(c, u, s, m, OP); }                                                         \
    CORE_FORCE_INLINE void i_##name##_ai(X86Cpu *c, const X86Uop *u, unsigned s, bool m) \
    { alu_ai(c, u, s, m, OP); }                                                         \
    CORE_FORCE_INLINE void i_##name##_ei(X86Cpu *c, const X86Uop *u, unsigned s, bool m) \
    { alu_ei(c, u, s, m, OP); }                                                         \
    FAMILY(f_##name##_eg, i_##name##_eg) FAMILY(f_##name##_ge, i_##name##_ge)           \
    FAMILY(f_##name##_ai, i_##name##_ai) FAMILY(f_##name##_ei, i_##name##_ei)

ALU_OPS(ALU_FAMILIES)

CORE_FORCE_INLINE void i_test_eg(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    alu(c, ALU_AND, size, rm_get(c, u, size, mem), x86_reg_get(c, u->reg, size));
}
FAMILY(f_test_eg, i_test_eg)

CORE_FORCE_INLINE void i_test_ai(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    alu(c, ALU_AND, size, x86_reg_get(c, X86_EAX, size), u->imm);
}
FAMILY(f_test_ai, i_test_ai)

CORE_FORCE_INLINE void i_test_ei(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    alu(c, ALU_AND, size, rm_get(c, u, size, mem), u->imm);
}
FAMILY(f_test_ei, i_test_ei)

CORE_FORCE_INLINE uint32_t inc_dec(X86Cpu *c, unsigned size, uint32_t a, bool dec)
{
    uint32_t r = (dec ? a - 1 : a + 1) & x86_mask(size);
    /* CF is kept: it goes into eflags, where the INC/DEC lazy state reads it. */
    c->s.eflags = (c->s.eflags & ~X86_FLAG_CF) | (x86_flag_cf(c) ? X86_FLAG_CF : 0);
    x86_lazy_set(c, dec ? X86_LAZY_DEC : X86_LAZY_INC, size, a, 1, r);
    return r;
}

CORE_FORCE_INLINE void i_inc_rm(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    Rmw at;
    uint32_t a = rmw_get(c, u, size, mem, &at);
    rmw_set(c, u, size, mem, &at, inc_dec(c, size, a, false));
}
FAMILY(f_inc_rm, i_inc_rm)

CORE_FORCE_INLINE void i_dec_rm(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    Rmw at;
    uint32_t a = rmw_get(c, u, size, mem, &at);
    rmw_set(c, u, size, mem, &at, inc_dec(c, size, a, true));
}
FAMILY(f_dec_rm, i_dec_rm)

/* INC/DEC r16/r32 (40-4F): the register is in the opcode. */
CORE_FORCE_INLINE void i_inc_r(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_reg_set(c, u->op & 7, size, inc_dec(c, size, x86_reg_get(c, u->op & 7, size), false));
}
FAMILY_V(f_inc_r, i_inc_r)

CORE_FORCE_INLINE void i_dec_r(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_reg_set(c, u->op & 7, size, inc_dec(c, size, x86_reg_get(c, u->op & 7, size), true));
}
FAMILY_V(f_dec_r, i_dec_r)

CORE_FORCE_INLINE void i_not(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    Rmw at;
    uint32_t a = rmw_get(c, u, size, mem, &at);
    rmw_set(c, u, size, mem, &at, ~a & x86_mask(size));
}
FAMILY(f_not, i_not)

CORE_FORCE_INLINE void i_neg(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    Rmw at;
    uint32_t a = rmw_get(c, u, size, mem, &at);
    uint32_t r = (0 - a) & x86_mask(size);
    rmw_set(c, u, size, mem, &at, r);
    x86_lazy_set(c, X86_LAZY_SUB, size, 0, a, r);
}
FAMILY(f_neg, i_neg)

/* Rotates and shifts of `a` by `count` (already masked to 5 bits). */
CORE_FORCE_INLINE uint32_t shift(X86Cpu *c, unsigned op, unsigned size, uint32_t a,
                                 unsigned count)
{
    unsigned bits = size * 8;
    uint32_t m = x86_mask(size);
    uint32_t sign = x86_sign(size);
    uint32_t r;
    bool cf;
    switch (op) {
    case 0:   /* ROL */
        r = ((a << (count % bits)) | (a >> ((bits - count % bits) % bits))) & m;
        cf = (r & 1) != 0;
        x86_flags_sync(c);
        c->s.eflags = (c->s.eflags & ~(X86_FLAG_CF | X86_FLAG_OF)) |
                      (cf ? X86_FLAG_CF : 0) | (((r & sign) != 0) != cf ? X86_FLAG_OF : 0);
        return r;
    case 1:   /* ROR */
        r = ((a >> (count % bits)) | (a << ((bits - count % bits) % bits))) & m;
        cf = (r & sign) != 0;
        x86_flags_sync(c);
        c->s.eflags = (c->s.eflags & ~(X86_FLAG_CF | X86_FLAG_OF)) |
                      (cf ? X86_FLAG_CF : 0) |
                      (((r ^ (r << 1)) & sign) ? X86_FLAG_OF : 0);
        return r;
    case 2:   /* RCL */
    case 3: { /* RCR */
        uint64_t wide = (uint64_t)a | (uint64_t)x86_flag_cf(c) << bits;
        unsigned n = count % (bits + 1);
        uint64_t all = ((uint64_t)1 << (bits + 1)) - 1;
        if (op == 2) {
            wide = ((wide << n) | (wide >> ((bits + 1 - n) % (bits + 1)))) & all;
        } else {
            wide = ((wide >> n) | (wide << ((bits + 1 - n) % (bits + 1)))) & all;
        }
        r = (uint32_t)wide & m;
        cf = ((wide >> bits) & 1) != 0;
        x86_flags_sync(c);
        c->s.eflags &= ~(X86_FLAG_CF | X86_FLAG_OF);
        c->s.eflags |= cf ? X86_FLAG_CF : 0;
        if (op == 2) {
            c->s.eflags |= ((r & sign) != 0) != cf ? X86_FLAG_OF : 0;
        } else {
            c->s.eflags |= ((r ^ (r << 1)) & sign) ? X86_FLAG_OF : 0;
        }
        return r;
    }
    case 4:   /* SHL */
    case 6:   /* SAL */
        r = (a << count) & m;
        x86_lazy_set(c, X86_LAZY_SHL, size, a, count, r);
        return r;
    case 5:   /* SHR */
        r = a >> count;
        x86_lazy_set(c, X86_LAZY_SHR, size, a, count, r);
        return r;
    default:  /* SAR */
        r = (uint32_t)((int32_t)x86_sext(a, size) >> count) & m;
        x86_lazy_set(c, X86_LAZY_SAR, size, a, count, r);
        return r;
    }
}

CORE_FORCE_INLINE void shift_rm(X86Cpu *c, const X86Uop *u, unsigned size, bool mem,
                                unsigned op, unsigned count)
{
    Rmw at;
    uint32_t a;
    count &= 0x1F;
    if (count == 0) {   /* nothing changes, flags included (the operand is still read) */
        rm_get(c, u, size, mem);
        return;
    }
    a = rmw_get(c, u, size, mem, &at);
    rmw_set(c, u, size, mem, &at, shift(c, op, size, a, count));
}

/* Count in the immediate (C0, C1; D0 and D1 get an immediate of 1) or in CL. */
#define SHIFT_FAMILIES(name, OP)                                                         \
    CORE_FORCE_INLINE void i_##name##_i(X86Cpu *c, const X86Uop *u, unsigned s, bool m)  \
    { shift_rm(c, u, s, m, OP, u->imm); }                                                \
    CORE_FORCE_INLINE void i_##name##_cl(X86Cpu *c, const X86Uop *u, unsigned s, bool m) \
    { shift_rm(c, u, s, m, OP, c->s.regs[X86_ECX]); }                                    \
    FAMILY(f_##name##_i, i_##name##_i) FAMILY(f_##name##_cl, i_##name##_cl)

SHIFT_FAMILIES(rol, 0) SHIFT_FAMILIES(ror, 1) SHIFT_FAMILIES(rcl, 2) SHIFT_FAMILIES(rcr, 3)
SHIFT_FAMILIES(shl, 4) SHIFT_FAMILIES(shr, 5) SHIFT_FAMILIES(sal, 6) SHIFT_FAMILIES(sar, 7)

/* SHLD and SHRD. */
CORE_FORCE_INLINE void double_shift(X86Cpu *c, const X86Uop *u, unsigned size, bool mem,
                                    bool left, unsigned count)
{
    unsigned bits = size * 8;
    uint32_t m = x86_mask(size);
    uint32_t b = x86_reg_get(c, u->reg, size);
    uint64_t wide;
    uint32_t a, r;
    bool cf;
    Rmw at;
    count &= 0x1F;
    if (count == 0) {
        return;
    }
    a = rmw_get(c, u, size, mem, &at);
    if (left) {
        wide = ((uint64_t)a << bits | b) << count;
        r = (uint32_t)(wide >> bits) & m;
        cf = ((wide >> (bits * 2)) & 1) != 0;
    } else {
        wide = ((uint64_t)b << bits | a) >> (count - 1);
        cf = (wide & 1) != 0;
        r = (uint32_t)(wide >> 1) & m;
    }
    rmw_set(c, u, size, mem, &at, r);
    flags_result(c, size, r, cf, ((r ^ a) & x86_sign(size)) != 0);
}

CORE_FORCE_INLINE void i_shld_i(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    double_shift(c, u, s, m, true, u->imm);
}
CORE_FORCE_INLINE void i_shld_cl(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    double_shift(c, u, s, m, true, c->s.regs[X86_ECX]);
}
CORE_FORCE_INLINE void i_shrd_i(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    double_shift(c, u, s, m, false, u->imm);
}
CORE_FORCE_INLINE void i_shrd_cl(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    double_shift(c, u, s, m, false, c->s.regs[X86_ECX]);
}
GENERIC(f_shld_i, i_shld_i) GENERIC(f_shld_cl, i_shld_cl)
GENERIC(f_shrd_i, i_shrd_i) GENERIC(f_shrd_cl, i_shrd_cl)

/* Signed and unsigned products; returns the low half, `high` the rest. */
CORE_FORCE_INLINE uint32_t multiply(X86Cpu *c, unsigned size, uint32_t a, uint32_t b, bool sign,
                                    uint32_t *high)
{
    uint32_t low;
    bool overflow;
    if (sign) {
        int64_t p = (int64_t)(int32_t)x86_sext(a, size) * (int32_t)x86_sext(b, size);
        low = (uint32_t)p & x86_mask(size);
        *high = (uint32_t)((uint64_t)p >> (size * 8)) & x86_mask(size);
        overflow = (int64_t)(int32_t)x86_sext(low, size) != p;
    } else {
        uint64_t p = (uint64_t)a * b;
        low = (uint32_t)p & x86_mask(size);
        *high = (uint32_t)(p >> (size * 8)) & x86_mask(size);
        overflow = *high != 0;
    }
    flags_result(c, size, low, overflow, overflow);
    return low;
}

/* MUL and IMUL with one operand: AX, DX:AX or EDX:EAX. */
CORE_FORCE_INLINE void mul_acc(X86Cpu *c, const X86Uop *u, unsigned size, bool mem, bool sign)
{
    uint32_t high;
    uint32_t r = multiply(c, size, x86_reg_get(c, X86_EAX, size), rm_get(c, u, size, mem), sign,
                          &high);
    if (size == 1) {
        x86_reg_set(c, X86_EAX, 2, high << 8 | r);
    } else {
        x86_reg_set(c, X86_EAX, size, r);
        x86_reg_set(c, X86_EDX, size, high);
    }
}

CORE_FORCE_INLINE void i_mul(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    mul_acc(c, u, s, m, false);
}
FAMILY(f_mul, i_mul)

CORE_FORCE_INLINE void i_imul1(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    mul_acc(c, u, s, m, true);
}
FAMILY(f_imul1, i_imul1)

/* IMUL Gv,Ev,imm (69, 6B) and IMUL Gv,Ev (0F AF: the immediate is Gv). */
CORE_FORCE_INLINE void i_imul3(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t high;
    x86_reg_set(c, u->reg, size, multiply(c, size, rm_get(c, u, size, mem), u->imm, true, &high));
}
FAMILY_V(f_imul3, i_imul3)

CORE_FORCE_INLINE void i_imul2(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t high;
    x86_reg_set(c, u->reg, size, multiply(c, size, x86_reg_get(c, u->reg, size),
                                          rm_get(c, u, size, mem), true, &high));
}
FAMILY_V(f_imul2, i_imul2)

CORE_FORCE_INLINE void divide(X86Cpu *c, unsigned size, uint32_t divisor, bool sign)
{
    unsigned bits = size * 8;
    uint64_t dividend;
    uint64_t q, rem;
    if (size == 1) {
        dividend = c->s.regs[X86_EAX] & 0xFFFF;
    } else {
        dividend = (uint64_t)x86_reg_get(c, X86_EDX, size) << bits |
                   x86_reg_get(c, X86_EAX, size);
    }
    if (divisor == 0) {
        x86_fault(c, X86_EXC_DE);
    }
    if (sign) {
        int64_t n = size == 4 ? (int64_t)dividend
                              : (int64_t)(dividend << (64 - bits * 2)) >> (64 - bits * 2);
        int64_t d = (int32_t)x86_sext(divisor, size);
        int64_t limit = (int64_t)1 << (bits - 1);
        int64_t sq;
        if (d == -1 && n == INT64_MIN) {
            x86_fault(c, X86_EXC_DE);
        }
        sq = n / d;
        if (sq >= limit || sq < -limit) {
            x86_fault(c, X86_EXC_DE);
        }
        q = (uint64_t)sq;
        rem = (uint64_t)(n % d);
    } else {
        q = dividend / divisor;
        rem = dividend % divisor;
        if (q > x86_mask(size)) {
            x86_fault(c, X86_EXC_DE);
        }
    }
    if (size == 1) {
        x86_reg_set(c, X86_EAX, 2, ((uint32_t)rem & 0xFF) << 8 | ((uint32_t)q & 0xFF));
    } else {
        x86_reg_set(c, X86_EAX, size, (uint32_t)q);
        x86_reg_set(c, X86_EDX, size, (uint32_t)rem);
    }
}

CORE_FORCE_INLINE void i_div(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    divide(c, s, rm_get(c, u, s, m), false);
}
FAMILY(f_div, i_div)

CORE_FORCE_INLINE void i_idiv(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    divide(c, s, rm_get(c, u, s, m), true);
}
FAMILY(f_idiv, i_idiv)

/* ---- BCD ------------------------------------------------------------- */

static void decimal_adjust(X86Cpu *c, bool subtract)
{
    uint8_t al = x86_al(c);
    uint8_t old = al;
    bool cf = x86_flag_cf(c);
    bool af = x86_flag_af(c);
    bool new_cf = false;
    if ((al & 0x0F) > 9 || af) {
        new_cf = cf || (subtract ? al < 6 : al > 0xF9);
        al = (uint8_t)(subtract ? al - 6 : al + 6);
        af = true;
    } else {
        af = false;
    }
    if (old > 0x99 || cf) {
        al = (uint8_t)(subtract ? al - 0x60 : al + 0x60);
        new_cf = true;
    }
    x86_reg_set(c, X86_EAX, 1, al);
    flags_result(c, 1, al, new_cf, false);
    c->s.eflags |= af ? X86_FLAG_AF : 0;
}

static void ascii_adjust(X86Cpu *c, bool subtract)
{
    uint8_t al = x86_al(c);
    uint8_t ah = x86_ah(c);
    bool adjust = (al & 0x0F) > 9 || x86_flag_af(c);
    if (adjust) {
        al = (uint8_t)(subtract ? al - 6 : al + 6);
        ah = (uint8_t)(subtract ? ah - 1 : ah + 1);
    }
    x86_reg_set(c, X86_EAX, 2, (uint32_t)ah << 8 | (al & 0x0Fu));
    x86_flags_sync(c);
    c->s.eflags &= ~(X86_FLAG_AF | X86_FLAG_CF);
    c->s.eflags |= adjust ? X86_FLAG_AF | X86_FLAG_CF : 0;
}

CORE_FORCE_INLINE void i_bcd(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t a;
    unsigned base = u->imm & 0xFF;
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    switch (u->op) {
    case 0x27: decimal_adjust(c, false); break;
    case 0x2F: decimal_adjust(c, true); break;
    case 0x37: ascii_adjust(c, false); break;
    case 0x3F: ascii_adjust(c, true); break;
    case 0xD4:   /* AAM */
        if (base == 0) {
            x86_fault(c, X86_EXC_DE);
        }
        a = x86_al(c);
        x86_reg_set(c, X86_EAX, 2, (a / base) << 8 | (a % base));
        flags_result(c, 1, a % base, false, false);
        break;
    default:     /* AAD */
        a = (x86_al(c) + x86_ah(c) * base) & 0xFF;
        x86_reg_set(c, X86_EAX, 2, a);
        flags_result(c, 1, a, false, false);
        break;
    }
}
GENERIC(f_bcd, i_bcd)

/* ---- Moves ------------------------------------------------------------- */

CORE_FORCE_INLINE void i_mov_eg(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    rm_set(c, u, size, mem, x86_reg_get(c, u->reg, size));
}
FAMILY(f_mov_eg, i_mov_eg)

CORE_FORCE_INLINE void i_mov_ge(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    x86_reg_set(c, u->reg, size, rm_get(c, u, size, mem));
}
FAMILY(f_mov_ge, i_mov_ge)

CORE_FORCE_INLINE void i_mov_ei(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    rm_set(c, u, size, mem, u->imm);
}
FAMILY(f_mov_ei, i_mov_ei)

/* MOV r,imm (B0-BF): the register is in the opcode. */
CORE_FORCE_INLINE void i_mov_ri(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_reg_set(c, u->op & 7, size, u->imm);
}
FAMILY(f_mov_ri, i_mov_ri)

/* MOV AL/eAX with a memory offset (A0-A3). */
CORE_FORCE_INLINE void i_mov_ao(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_reg_set(c, X86_EAX, size, x86_read(c, u->seg, u->disp, size));
}
FAMILY(f_mov_ao, i_mov_ao)

CORE_FORCE_INLINE void i_mov_oa(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_write(c, u->seg, u->disp, size, x86_reg_get(c, X86_EAX, size));
}
FAMILY(f_mov_oa, i_mov_oa)

CORE_FORCE_INLINE void i_xchg(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    Rmw at;
    uint32_t a = rmw_get(c, u, size, mem, &at);
    rmw_set(c, u, size, mem, &at, x86_reg_get(c, u->reg, size));
    x86_reg_set(c, u->reg, size, a);
}
FAMILY(f_xchg, i_xchg)

CORE_FORCE_INLINE void i_xchg_a(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t a = x86_reg_get(c, u->op & 7, size);
    CORE_UNUSED(mem);
    x86_reg_set(c, u->op & 7, size, x86_reg_get(c, X86_EAX, size));
    x86_reg_set(c, X86_EAX, size, a);
}
FAMILY_V(f_xchg_a, i_xchg_a)

CORE_FORCE_INLINE void i_lea(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_reg_set(c, u->reg, size, ea(u));
}
FAMILY_V(f_lea, i_lea)

/* MOVZX and MOVSX: the source size is in the opcode (B6/BE byte, B7/BF word). */
CORE_FORCE_INLINE void movx(X86Cpu *c, const X86Uop *u, unsigned size, bool mem, unsigned from,
                            bool sign)
{
    uint32_t v = rm_get(c, u, from, mem);
    x86_reg_set(c, u->reg, size, sign ? x86_sext(v, from) : v);
}
CORE_FORCE_INLINE void i_movzx_b(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    movx(c, u, s, m, 1, false);
}
CORE_FORCE_INLINE void i_movzx_w(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    movx(c, u, s, m, 2, false);
}
CORE_FORCE_INLINE void i_movsx_b(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    movx(c, u, s, m, 1, true);
}
CORE_FORCE_INLINE void i_movsx_w(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    movx(c, u, s, m, 2, true);
}
FAMILY_V(f_movzx_b, i_movzx_b) FAMILY_V(f_movzx_w, i_movzx_w)
FAMILY_V(f_movsx_b, i_movsx_b) FAMILY_V(f_movsx_w, i_movsx_w)

CORE_FORCE_INLINE void i_convert(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t a;
    CORE_UNUSED(mem);
    if (u->op == 0x98) {   /* CBW, CWDE */
        a = x86_reg_get(c, X86_EAX, size / 2);
        x86_reg_set(c, X86_EAX, size, x86_sext(a, size / 2));
    } else {               /* CWD, CDQ */
        a = x86_reg_get(c, X86_EAX, size);
        x86_reg_set(c, X86_EDX, size, (a & x86_sign(size)) ? 0xFFFFFFFFu : 0);
    }
}
GENERIC(f_convert, i_convert)

CORE_FORCE_INLINE void i_xlat(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t off = (c->s.regs[X86_EBX] + x86_al(c)) & u->amask;
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    x86_reg_set(c, X86_EAX, 1, x86_read(c, u->seg, off, 1));
}
GENERIC(f_xlat, i_xlat)

CORE_FORCE_INLINE void i_salc(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(u);
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    x86_reg_set(c, X86_EAX, 1, x86_flag_cf(c) ? 0xFF : 0);
}
GENERIC(f_salc, i_salc)

CORE_FORCE_INLINE void i_nop(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(c);
    CORE_UNUSED(u);
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
}
GENERIC(f_nop, i_nop)

/* ---- Stack ------------------------------------------------------------- */

CORE_FORCE_INLINE void i_push_r(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_push(c, size, x86_reg_get(c, u->op & 7, size));
}
FAMILY_V(f_push_r, i_push_r)

CORE_FORCE_INLINE void i_pop_r(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t v = x86_stack_peek(c, 0, size);
    CORE_UNUSED(mem);
    x86_stack_drop(c, size);
    x86_reg_set(c, u->op & 7, size, v);
}
FAMILY_V(f_pop_r, i_pop_r)

CORE_FORCE_INLINE void i_push_i(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_push(c, size, u->imm);
}
FAMILY_V(f_push_i, i_push_i)

CORE_FORCE_INLINE void i_push_e(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    x86_push(c, size, rm_get(c, u, size, mem));
}
FAMILY_V(f_push_e, i_push_e)

CORE_FORCE_INLINE void i_pop_e(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t v = x86_stack_peek(c, 0, size);
    x86_stack_drop(c, size);
    rm_set(c, u, size, mem, v);   /* the address is computed with ESP already popped */
}
GENERIC(f_pop_e, i_pop_e)

/* Segment register of PUSH/POP sreg: in bits 3-5 (06-1F), FS or GS (0F A0-A9). */
CORE_FORCE_INLINE unsigned sreg_of(const X86Uop *u)
{
    if (u->op < 0x100) {
        return (u->op >> 3) & 3;
    }
    return (u->op & 0xFF) < 0xA8 ? X86_FS : X86_GS;
}

static void load_segment(X86Cpu *c, unsigned seg, uint16_t selector)
{
    x86_load_segment(c, seg, selector);
    if (seg == X86_SS) {
        c->inhibit = true;
        x86_event_update(c);
    }
}

CORE_FORCE_INLINE void i_push_s(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_push(c, size, c->s.seg[sreg_of(u)].selector);
}
GENERIC(f_push_s, i_push_s)

CORE_FORCE_INLINE void i_pop_s(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint16_t v = (uint16_t)x86_stack_peek(c, 0, size);
    CORE_UNUSED(mem);
    load_segment(c, sreg_of(u), v);
    x86_stack_drop(c, size);
}
GENERIC(f_pop_s, i_pop_s)

CORE_FORCE_INLINE void i_pusha(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t sp = c->s.regs[X86_ESP];
    unsigned r;
    CORE_UNUSED(u);
    CORE_UNUSED(mem);
    for (r = 0; r < 8; r++) {
        x86_push(c, size, r == X86_ESP ? sp : c->s.regs[r]);
    }
}
GENERIC(f_pusha, i_pusha)

CORE_FORCE_INLINE void i_popa(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t v[8];
    unsigned r;
    CORE_UNUSED(u);
    CORE_UNUSED(mem);
    for (r = 0; r < 8; r++) {
        v[r] = x86_stack_peek(c, (7 - r) * size, size);
    }
    x86_stack_drop(c, 8 * size);
    for (r = 0; r < 8; r++) {
        if (r != X86_ESP) {
            x86_reg_set(c, r, size, v[r]);
        }
    }
}
GENERIC(f_popa, i_popa)

CORE_FORCE_INLINE void i_pushf(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(u);
    CORE_UNUSED(mem);
    if (c->mode == X86_MODE_V86 && x86_iopl(c) < 3) {
        x86_fault(c, X86_EXC_GP);
    }
    x86_push(c, size, x86_flags_get(c) & ~(X86_FLAG_RF | X86_FLAG_VM));
}
GENERIC(f_pushf, i_pushf)

CORE_FORCE_INLINE void i_popf(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t v = x86_stack_peek(c, 0, size);
    uint32_t mask = x86_popf_mask(c, size);
    CORE_UNUSED(u);
    CORE_UNUSED(mem);
    x86_stack_drop(c, size);
    x86_flags_set(c, v, mask);
}
GENERIC(f_popf, i_popf)

CORE_FORCE_INLINE void i_enter(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    unsigned level = u->imm2 & 0x1F;
    unsigned stack_size = x86_stack32(c) ? 4 : 2;
    uint32_t bp = c->s.regs[X86_EBP];
    uint32_t frame;
    unsigned i;
    CORE_UNUSED(mem);
    x86_push(c, size, bp);
    frame = c->s.regs[X86_ESP];
    for (i = 1; i < level; i++) {
        bp = stack_size == 4 ? bp - size : (bp & 0xFFFF0000u) | ((bp - size) & 0xFFFF);
        x86_push(c, size, x86_read(c, X86_SS, stack_size == 4 ? bp : bp & 0xFFFF, size));
    }
    if (level > 0) {
        x86_push(c, size, frame);
    }
    x86_reg_set(c, X86_EBP, size, frame);
    x86_reg_set(c, X86_ESP, stack_size, c->s.regs[X86_ESP] - (u->imm & 0xFFFF));
    c->budget -= level > 1 ? 4 * level : level * 2;
}
GENERIC(f_enter, i_enter)

CORE_FORCE_INLINE void i_leave(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(u);
    CORE_UNUSED(mem);
    x86_reg_set(c, X86_ESP, x86_stack32(c) ? 4 : 2, c->s.regs[X86_EBP]);
    x86_reg_set(c, X86_EBP, size, x86_pop(c, size));
}
GENERIC(f_leave, i_leave)

/* ---- Control transfers -------------------------------------------------- */

/* Jumps to `target` in the current code segment (16 bits with 16-bit
 * operands); #GP beyond the limit. */
CORE_FORCE_INLINE void jump(X86Cpu *c, uint32_t target, unsigned size)
{
    if (size == 2) {
        target &= 0xFFFF;
    }
    if (CORE_UNLIKELY(target > c->s.seg[X86_CS].limit)) {
        x86_fault(c, X86_EXC_GP);
    }
    c->s.eip = target;
}

/* A taken jump refills the prefetch queue: the model's cycles more than
 * not taken (4 on the 386, 2 on the 486). */
CORE_FORCE_INLINE void jump_taken(X86Cpu *c, const X86Uop *u, unsigned size)
{
    jump(c, c->s.eip + u->imm, size);
    c->budget -= c->model->costs.taken;
}

#define JCC_FAMILIES(cc)                                                              \
    CORE_FORCE_INLINE void i_jcc##cc(X86Cpu *c, const X86Uop *u, unsigned s, bool m) \
    {                                                                                 \
        CORE_UNUSED(m);                                                               \
        if (x86_condition(c, cc)) {                                                   \
            jump_taken(c, u, s);                                                      \
        }                                                                             \
    }                                                                                 \
    FAMILY_V(f_jcc##cc, i_jcc##cc)                                                    \
    CORE_FORCE_INLINE void i_setcc##cc(X86Cpu *c, const X86Uop *u, unsigned s, bool m) \
    {                                                                                 \
        CORE_UNUSED(s);                                                               \
        rm_set(c, u, 1, m, x86_condition(c, cc) ? 1 : 0);                             \
    }                                                                                 \
    GENERIC(f_setcc##cc, i_setcc##cc)

JCC_FAMILIES(0) JCC_FAMILIES(1) JCC_FAMILIES(2) JCC_FAMILIES(3)
JCC_FAMILIES(4) JCC_FAMILIES(5) JCC_FAMILIES(6) JCC_FAMILIES(7)
JCC_FAMILIES(8) JCC_FAMILIES(9) JCC_FAMILIES(10) JCC_FAMILIES(11)
JCC_FAMILIES(12) JCC_FAMILIES(13) JCC_FAMILIES(14) JCC_FAMILIES(15)

CORE_FORCE_INLINE void i_jmp(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    jump(c, c->s.eip + u->imm, size);
}
FAMILY_V(f_jmp, i_jmp)

CORE_FORCE_INLINE void i_call(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t back = c->s.eip;
    CORE_UNUSED(mem);
    x86_push(c, size, back);
    jump(c, back + u->imm, size);
}
FAMILY_V(f_call, i_call)

CORE_FORCE_INLINE void i_jmp_e(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    jump(c, rm_get(c, u, size, mem), size);
}
FAMILY_V(f_jmp_e, i_jmp_e)

CORE_FORCE_INLINE void i_call_e(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t target = rm_get(c, u, size, mem);
    x86_push(c, size, c->s.eip);
    jump(c, target, size);
}
FAMILY_V(f_call_e, i_call_e)

CORE_FORCE_INLINE void i_ret(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    jump(c, x86_stack_peek(c, 0, size), size);
    x86_stack_drop(c, size + (u->op == 0xC2 ? (u->imm & 0xFFFF) : 0));
}
FAMILY_V(f_ret, i_ret)

CORE_FORCE_INLINE void i_far_direct(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    if (u->op == 0x9A) {
        x86_far_call(c, u->imm2, u->imm, size);
    } else {
        x86_far_jump(c, u->imm2, u->imm, size);
    }
}
GENERIC(f_far_direct, i_far_direct)

/* CALL FAR [m] and JMP FAR [m] (FF /3, FF /5). */
CORE_FORCE_INLINE void i_far_indirect(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t offset = x86_read(c, u->seg, ea(u), size);
    uint16_t selector = (uint16_t)x86_read(c, u->seg, ea_plus(u, size), 2);
    CORE_UNUSED(mem);
    if (u->reg == 3) {
        x86_far_call(c, selector, offset, size);
    } else {
        x86_far_jump(c, selector, offset, size);
    }
}
GENERIC(f_far_indirect, i_far_indirect)

CORE_FORCE_INLINE void i_retf(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    x86_far_return(c, size, u->op == 0xCA ? (u->imm & 0xFFFF) : 0);
}
GENERIC(f_retf, i_retf)

CORE_FORCE_INLINE void i_iret(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(u);
    CORE_UNUSED(mem);
    x86_iret(c, size);
}
GENERIC(f_iret, i_iret)

/* INT n, INT3 and INTO check the gate's privilege; ICEBP (F1) is raised
 * as the debug exception, which does not. */
CORE_FORCE_INLINE void i_int(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    if (CORE_UNLIKELY(c->watching_vectors) && u->op != 0xF1 &&
        x86_soft_interrupt_watched(c, u->op == 0xCC ? X86_EXC_BP
                                      : u->op == 0xCE ? X86_EXC_OF : (u->imm & 0xFF))) {
        return;   /* stopped before it */
    }
    switch (u->op) {
    case 0xCC: x86_interrupt(c, X86_EXC_BP, c->s.eip, X86_INT_SOFTWARE, 0); break;
    case 0xF1: x86_interrupt(c, X86_EXC_DB, c->s.eip, X86_INT_EXCEPTION, 0); break;
    case 0xCE:
        if (x86_flag_of(c)) {
            c->budget -= 32;
            x86_interrupt(c, X86_EXC_OF, c->s.eip, X86_INT_SOFTWARE, 0);
        }
        break;
    default:   x86_interrupt(c, u->imm & 0xFF, c->s.eip, X86_INT_SOFTWARE, 0); break;
    }
}
GENERIC(f_int, i_int)

/* Counter of LOOP, JCXZ and string instructions: CX or ECX. */
CORE_FORCE_INLINE uint32_t counter_get(const X86Cpu *c, const X86Uop *u)
{
    return c->s.regs[X86_ECX] & u->amask;
}

CORE_FORCE_INLINE void counter_set(X86Cpu *c, const X86Uop *u, uint32_t v)
{
    x86_reg_set(c, X86_ECX, u->amask == 0xFFFF ? 2 : 4, v);
}

CORE_FORCE_INLINE void i_loop(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t count = (counter_get(c, u) - 1) & u->amask;
    bool go = count != 0;
    CORE_UNUSED(mem);
    counter_set(c, u, count);
    if (u->op == 0xE0) {
        go = go && !x86_flag_zf(c);
    } else if (u->op == 0xE1) {
        go = go && x86_flag_zf(c);
    }
    if (go) {
        jump_taken(c, u, size);
    }
}
FAMILY_V(f_loop, i_loop)

CORE_FORCE_INLINE void i_jcxz(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(mem);
    if (counter_get(c, u) == 0) {
        jump_taken(c, u, size);
    }
}
FAMILY_V(f_jcxz, i_jcxz)

/* ---- Segments ------------------------------------------------------- */

CORE_FORCE_INLINE void i_mov_es(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    if (u->reg >= X86_SEG_COUNT) {
        x86_fault(c, X86_EXC_UD);
    }
    rm_set(c, u, mem ? 2 : size, mem, c->s.seg[u->reg].selector);
}
GENERIC(f_mov_es, i_mov_es)

CORE_FORCE_INLINE void i_mov_se(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(size);
    if (u->reg >= X86_SEG_COUNT || u->reg == X86_CS) {
        x86_fault(c, X86_EXC_UD);
    }
    load_segment(c, u->reg, (uint16_t)rm_get(c, u, 2, mem));
}
GENERIC(f_mov_se, i_mov_se)

/* LES, LDS, LSS, LFS, LGS: offset then selector from memory. */
CORE_FORCE_INLINE void i_load_far(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    static const uint8_t SEG_OF[8] = { X86_ES, X86_DS, X86_SS, 0, X86_FS, X86_GS, 0, 0 };
    uint32_t offset = x86_read(c, u->seg, ea(u), size);
    uint16_t selector = (uint16_t)x86_read(c, u->seg, ea_plus(u, size), 2);
    /* C4, C5 and 0F B2, B4, B5 */
    unsigned which = u->op < 0x100 ? u->op - 0xC4 : (u->op & 0xFF) - 0xB0;
    CORE_UNUSED(mem);
    load_segment(c, SEG_OF[which], selector);
    x86_reg_set(c, u->reg, size, offset);
}
GENERIC(f_load_far, i_load_far)

/* ---- Strings ------------------------------------------------------------- */

CORE_FORCE_INLINE uint32_t index_get(const X86Cpu *c, const X86Uop *u, unsigned r)
{
    return c->s.regs[r] & u->amask;
}

CORE_FORCE_INLINE void index_step(X86Cpu *c, const X86Uop *u, unsigned r, unsigned size)
{
    uint32_t delta = (c->s.eflags & X86_FLAG_DF) ? (uint32_t)-(int32_t)size : size;
    x86_reg_set(c, r, u->amask == 0xFFFF ? 2 : 4, c->s.regs[r] + delta);
}

/* One iteration; returns false when a REPE/REPNE condition ends the loop. */
CORE_FORCE_INLINE bool string_once(X86Cpu *c, const X86Uop *u, unsigned size, unsigned kind)
{
    uint32_t v;
    switch (kind) {
    case 0x6C:   /* INS */
        v = port_in(c, c->s.regs[X86_EDX] & 0xFFFF, size);
        x86_write(c, X86_ES, index_get(c, u, X86_EDI), size, v);
        index_step(c, u, X86_EDI, size);
        return true;
    case 0x6E:   /* OUTS */
        v = x86_read(c, u->seg, index_get(c, u, X86_ESI), size);
        port_out(c, c->s.regs[X86_EDX] & 0xFFFF, size, v);
        index_step(c, u, X86_ESI, size);
        return true;
    case 0xA4:   /* MOVS */
        v = x86_read(c, u->seg, index_get(c, u, X86_ESI), size);
        x86_write(c, X86_ES, index_get(c, u, X86_EDI), size, v);
        index_step(c, u, X86_ESI, size);
        index_step(c, u, X86_EDI, size);
        return true;
    case 0xA6:   /* CMPS */
        v = x86_read(c, u->seg, index_get(c, u, X86_ESI), size);
        alu(c, ALU_CMP, size, v, x86_read(c, X86_ES, index_get(c, u, X86_EDI), size));
        index_step(c, u, X86_ESI, size);
        index_step(c, u, X86_EDI, size);
        break;
    case 0xAA:   /* STOS */
        x86_write(c, X86_ES, index_get(c, u, X86_EDI), size, x86_reg_get(c, X86_EAX, size));
        index_step(c, u, X86_EDI, size);
        return true;
    case 0xAC:   /* LODS */
        x86_reg_set(c, X86_EAX, size, x86_read(c, u->seg, index_get(c, u, X86_ESI), size));
        index_step(c, u, X86_ESI, size);
        return true;
    default:     /* SCAS */
        v = x86_read(c, X86_ES, index_get(c, u, X86_EDI), size);
        alu(c, ALU_CMP, size, x86_reg_get(c, X86_EAX, size), v);
        index_step(c, u, X86_EDI, size);
        break;
    }
    /* CMPS and SCAS: REPE goes on while equal, REPNE while different. */
    return (u->flags & X86_UOP_REP) ? x86_flag_zf(c) : !x86_flag_zf(c);
}

/* How many of `n` elements of `size` bytes from `index` (forward) fit in
 * the range from `lo` (span `span`) without wrapping the index (`amask`). */
CORE_FORCE_INLINE uint32_t string_fit(uint32_t index, unsigned size, uint32_t lo, int64_t span,
                                      uint32_t amask, uint32_t n)
{
    int64_t room = span - (int64_t)(uint32_t)(index - lo);   /* bytes after the first */
    int64_t wrap = (int64_t)amask - index;
    int64_t whole;
    if (room < 0) {
        return 0;
    }
    whole = ((wrap < room ? wrap : room) + 1) / size;
    return whole < (int64_t)n ? (uint32_t)whole : n;
}

/* REP MOVS and REP STOS forward over plain RAM: as many elements at once
 * as fit in the pages and segments of both operands and in the budget.
 * Returns how many were done (0: take the general path, which faults
 * where the segment ends). */
CORE_FORCE_INLINE uint32_t string_bulk(X86Cpu *c, const X86Uop *u, unsigned size, unsigned kind,
                                       uint32_t count)
{
    const X86Range *es = &c->range[X86_ES];
    uint32_t di = index_get(c, u, X86_EDI);
    uint32_t dst = c->s.seg[X86_ES].base + di;
    uint32_t n = count;
    uint32_t room = (X86_PAGE_SIZE - (dst & X86_PAGE_MASK)) / size;
    uint32_t afford = (uint32_t)(c->budget / u->cycles) + 1;
    uint8_t *to;
    if (c->s.eflags & X86_FLAG_DF) {
        return 0;
    }
    n = n < room ? n : room;
    n = n < afford ? n : afford;
    n = string_fit(di, size, es->write_lo, es->write_span, u->amask, n);
    if (n < 2 || (to = x86_page_write(c, dst)) == NULL) {
        return 0;
    }
    if (kind == 0xA4) {
        const X86Range *ds = &c->range[u->seg];
        uint32_t si = index_get(c, u, X86_ESI);
        uint32_t src = c->s.seg[u->seg].base + si;
        const uint8_t *from;
        uint32_t src_room = (X86_PAGE_SIZE - (src & X86_PAGE_MASK)) / size;
        n = n < src_room ? n : src_room;
        n = string_fit(si, size, ds->read_lo, ds->read_span, u->amask, n);
        if (n < 2 || (from = x86_page_read(c, src)) == NULL) {
            return 0;
        }
        /* Overlapping forward copies repeat bytes, as element by element. */
        if (from < to && to < from + (size_t)n * size) {
            return 0;
        }
        memmove(to, from, (size_t)n * size);
        x86_reg_set(c, X86_ESI, u->amask == 0xFFFF ? 2 : 4, si + n * size);
    } else {
        uint32_t v = x86_reg_get(c, X86_EAX, size);
        uint32_t i;
        if (size == 1) {
            memset(to, (int)v, n);
        } else {
            for (i = 0; i < n; i++) {
                store(to + (size_t)i * size, size, v);
            }
        }
    }
    x86_reg_set(c, X86_EDI, u->amask == 0xFFFF ? 2 : 4, di + n * size);
    c->budget -= (int64_t)(n - 1) * u->cycles;
    return n;
}

/* A string instruction, repeated while the budget lasts; when the budget
 * runs out first, EIP stays on it so it goes on later (as an interrupted
 * REP does). */
CORE_FORCE_INLINE void string_op(X86Cpu *c, const X86Uop *u, unsigned size, unsigned kind)
{
    uint32_t count;
    if (!(u->flags & (X86_UOP_REP | X86_UOP_REPNE))) {
        string_once(c, u, size, kind);
        return;
    }
    count = counter_get(c, u);
    while (count != 0) {
        bool more;
        uint32_t done = 0;
        if (kind == 0xA4 || kind == 0xAA) {
            done = string_bulk(c, u, size, kind, count);
        }
        if (done != 0) {
            count -= done;
            more = true;
        } else {
            more = string_once(c, u, size, kind);
            count--;
        }
        counter_set(c, u, count);
        if (!more || count == 0) {
            return;
        }
        if (c->budget <= 0) {
            c->s.eip = c->start_eip;
            return;
        }
        c->budget -= u->cycles;
    }
}

#define STRING_FAMILIES(name, KIND)                                                     \
    CORE_FORCE_INLINE void i_##name(X86Cpu *c, const X86Uop *u, unsigned s, bool m)      \
    {                                                                                   \
        CORE_UNUSED(m);                                                                 \
        string_op(c, u, s, KIND);                                                       \
    }                                                                                   \
    FAMILY(f_##name, i_##name)

STRING_FAMILIES(ins, 0x6C) STRING_FAMILIES(outs, 0x6E) STRING_FAMILIES(movs, 0xA4)
STRING_FAMILIES(cmps, 0xA6) STRING_FAMILIES(stos, 0xAA) STRING_FAMILIES(lods, 0xAC)
STRING_FAMILIES(scas, 0xAE)

/* ---- Ports and flags ----------------------------------------------------- */

CORE_FORCE_INLINE void i_in(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t port = (u->op & 8) ? c->s.regs[X86_EDX] & 0xFFFF : u->imm & 0xFF;   /* EC-ED */
    CORE_UNUSED(mem);
    x86_reg_set(c, X86_EAX, size, port_in(c, port, size));
}
GENERIC(f_in, i_in)

CORE_FORCE_INLINE void i_out(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t port = (u->op & 8) ? c->s.regs[X86_EDX] & 0xFFFF : u->imm & 0xFF;   /* EE-EF */
    CORE_UNUSED(mem);
    port_out(c, port, size, x86_reg_get(c, X86_EAX, size));
}
GENERIC(f_out, i_out)

CORE_FORCE_INLINE void i_flag_op(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    switch (u->op) {
    case 0xF5: flag_put(c, X86_FLAG_CF, !x86_flag_cf(c)); break;
    case 0xF8: flag_put(c, X86_FLAG_CF, false); break;
    case 0xF9: flag_put(c, X86_FLAG_CF, true); break;
    case 0xFA:
        x86_require_iopl(c);
        c->s.eflags &= ~X86_FLAG_IF;
        break;
    case 0xFB:
        x86_require_iopl(c);
        if (!(c->s.eflags & X86_FLAG_IF)) {
            c->inhibit = true;
            x86_event_update(c);
        }
        c->s.eflags |= X86_FLAG_IF;
        break;
    case 0xFC: c->s.eflags &= ~X86_FLAG_DF; break;
    case 0xFD: c->s.eflags |= X86_FLAG_DF; break;
    case 0x9E: x86_flags_set(c, x86_ah(c), 0xD5); break;            /* SAHF */
    default:   x86_reg_set(c, 4, 1, x86_flags_get(c)); break;      /* LAHF: AH */
    }
}
GENERIC(f_flag_op, i_flag_op)

/* ---- Bits ----------------------------------------------------------------- */

/* BT, BTS, BTR, BTC (`op` 0-3). A bit offset in a register may reach
 * outside a memory operand. */
CORE_FORCE_INLINE void bit_test(X86Cpu *c, const X86Uop *u, unsigned size, bool mem,
                                unsigned op, uint32_t offset, bool from_reg)
{
    unsigned bits = size * 8;
    uint32_t v, mask, off = 0;
    bool was;
    if (mem) {
        off = ea(u);
        if (from_reg) {
            int32_t units = (int32_t)x86_sext(offset, size) >> (size == 2 ? 4 : 5);
            off = (off + (uint32_t)(units * (int32_t)size)) & u->amask;
        }
    }
    offset &= bits - 1;
    mask = 1u << offset;
    v = mem ? x86_read(c, u->seg, off, size) : x86_reg_get(c, u->rm, size);
    was = (v & mask) != 0;
    if (op != 0) {
        v = op == 1 ? v | mask : op == 2 ? v & ~mask : v ^ mask;
        if (mem) {
            x86_write(c, u->seg, off, size, v);
        } else {
            x86_reg_set(c, u->rm, size, v);
        }
    }
    flag_put(c, X86_FLAG_CF, was);
}

CORE_FORCE_INLINE void i_bt_r(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    bit_test(c, u, s, m, ((u->op & 0xFF) >> 3) & 3, x86_reg_get(c, u->reg, s), true);
}
GENERIC(f_bt_r, i_bt_r)

CORE_FORCE_INLINE void i_bt_i(X86Cpu *c, const X86Uop *u, unsigned s, bool m)
{
    bit_test(c, u, s, m, u->reg & 3, u->imm, false);
}
GENERIC(f_bt_i, i_bt_i)

CORE_FORCE_INLINE void i_bit_scan(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t v = rm_get(c, u, size, mem);
    unsigned i;
    if (v == 0) {
        flag_put(c, X86_FLAG_ZF, true);
        return;
    }
    if (u->op == 0x1BD) {
        for (i = size * 8 - 1; !(v & (1u << i)); i--) {
        }
    } else {
        for (i = 0; !(v & (1u << i)); i++) {
        }
    }
    x86_reg_set(c, u->reg, size, i);
    flag_put(c, X86_FLAG_ZF, false);
}
GENERIC(f_bit_scan, i_bit_scan)

/* ---- System -------------------------------------------------------------- */

CORE_FORCE_INLINE void i_bound(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    int32_t index = (int32_t)x86_sext(x86_reg_get(c, u->reg, size), size);
    int32_t lower = (int32_t)x86_sext(x86_read(c, u->seg, ea(u), size), size);
    int32_t upper = (int32_t)x86_sext(x86_read(c, u->seg, ea_plus(u, size), size), size);
    CORE_UNUSED(mem);
    if (index < lower || index > upper) {
        x86_fault(c, X86_EXC_BR);
    }
}
GENERIC(f_bound, i_bound)

CORE_FORCE_INLINE void i_mov_cr(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    unsigned n = u->reg;
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    x86_require_cpl0(c);
    switch (u->op & 0xFF) {
    case 0x20:   /* MOV r32, CRn */
    case 0x22:
        if (n == 1 || n > 3) {
            x86_fault(c, X86_EXC_UD);
        }
        if ((u->op & 0xFF) == 0x20) {
            c->s.regs[u->rm] = c->s.cr[n];
        } else if (n == 0) {
            x86_write_cr0(c, c->s.regs[u->rm]);
        } else if (n == 3) {
            x86_write_cr3(c, c->s.regs[u->rm]);
        } else {
            c->s.cr[n] = c->s.regs[u->rm];
        }
        break;
    case 0x21:   /* DR4 and DR5 are DR6 and DR7 on the 386 */
        c->s.regs[u->rm] = c->s.dr[(n == 4 || n == 5) ? n + 2 : n];
        break;
    case 0x23:
        c->s.dr[(n == 4 || n == 5) ? n + 2 : n] = c->s.regs[u->rm];
        break;
    case 0x24:   /* TR6-TR7 on the 386, TR3-TR7 on the 486 */
        if (n < c->model->first_test_register) {
            x86_fault(c, X86_EXC_UD);
        }
        c->s.regs[u->rm] = c->s.tr[n];
        break;
    default:
        if (n < c->model->first_test_register) {
            x86_fault(c, X86_EXC_UD);
        }
        c->s.tr[n] = c->s.regs[u->rm];
        break;
    }
}
GENERIC(f_mov_cr, i_mov_cr)

/* Group 8 (0F 01): descriptor tables, the machine status word and the
 * 486's INVLPG. */
CORE_FORCE_INLINE void i_tables(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    X86TableReg *table = (u->reg & 1) ? &c->s.idtr : &c->s.gdtr;
    uint32_t base_mask = size == 4 ? 0xFFFFFFFFu : 0x00FFFFFFu;
    uint32_t msw;
    if (u->reg == 2 || u->reg == 3 || u->reg >= 6) {
        x86_require_cpl0(c);   /* LGDT, LIDT, LMSW, INVLPG */
    }
    switch (u->reg) {
    case 0:
    case 1:
        x86_write(c, u->seg, ea(u), 2, table->limit);
        x86_write(c, u->seg, ea_plus(u, 2), 4, table->base & base_mask);
        break;
    case 2:
    case 3: {
        uint16_t limit = (uint16_t)x86_read(c, u->seg, ea(u), 2);
        uint32_t base = x86_read(c, u->seg, ea_plus(u, 2), 4);
        table->limit = limit;
        table->base = base & base_mask;
        break;
    }
    case 4:
        rm_set(c, u, mem ? 2 : size, mem, c->s.cr[0] & 0xFFFF);
        break;
    case 6:   /* LMSW: PE, MP, EM, TS; PE cannot be cleared */
        msw = rm_get(c, u, 2, mem) & 0xF;
        x86_write_cr0(c, (c->s.cr[0] & ~0xEu) | msw | (c->s.cr[0] & X86_CR0_PE));
        break;
    default:   /* INVLPG (486): the page's translations forgotten */
        x86_cpu_invalidate_page(c, c->s.seg[u->seg].base + ea(u));
        break;
    }
}
GENERIC(f_tables, i_tables)

/* ---- The 486's own ------------------------------------------------------ */

/* CMPXCHG (0F B0, B1): the accumulator compared with r/m; equal, r/m takes
 * the register, else the accumulator takes r/m. The destination is
 * written either way (the 486's bus cycle). */
CORE_FORCE_INLINE void i_cmpxchg(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    Rmw at;
    uint32_t d = rmw_get(c, u, size, mem, &at);
    uint32_t a = x86_reg_get(c, X86_EAX, size);
    alu(c, ALU_CMP, size, a, d);
    if (a == d) {
        rmw_set(c, u, size, mem, &at, x86_reg_get(c, u->reg, size));
    } else {
        rmw_set(c, u, size, mem, &at, d);
        x86_reg_set(c, X86_EAX, size, d);
    }
}
FAMILY(f_cmpxchg, i_cmpxchg)

/* XADD (0F C0, C1): the register takes r/m, r/m their sum. */
CORE_FORCE_INLINE void i_xadd(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    Rmw at;
    uint32_t d = rmw_get(c, u, size, mem, &at);
    uint32_t sum = alu(c, ALU_ADD, size, d, x86_reg_get(c, u->reg, size));
    x86_reg_set(c, u->reg, size, d);
    rmw_set(c, u, size, mem, &at, sum);
}
FAMILY(f_xadd, i_xadd)

/* BSWAP (0F C8+r): the bytes of a 32-bit register reversed (with a 16-bit
 * operand size the 486's result is undefined: the 32-bit one is given). */
CORE_FORCE_INLINE void i_bswap(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t v = c->s.regs[u->op & 7];
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    c->s.regs[u->op & 7] = (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
}
GENERIC(f_bswap, i_bswap)

/* INVD and WBINVD (0F 08, 09): level 0; the caches are not modelled. */
CORE_FORCE_INLINE void i_cache(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(u);
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    x86_require_cpl0(c);
}
GENERIC(f_cache, i_cache)

/* CPUID (0F A2): leaf 0 the highest leaf and the vendor, leaf 1 the
 * model's signature and features; a higher leaf gives the highest's. */
CORE_FORCE_INLINE void i_cpuid(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t *r = c->s.regs;
    CORE_UNUSED(u);
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    if (r[X86_EAX] == 0) {
        r[X86_EAX] = 1;
        r[X86_EBX] = 0x756E6547u;   /* "Genu" */
        r[X86_EDX] = 0x49656E69u;   /* "ineI" */
        r[X86_ECX] = 0x6C65746Eu;   /* "ntel" */
        return;
    }
    r[X86_EAX] = c->model->cpuid_signature;
    r[X86_EBX] = 0;
    r[X86_ECX] = 0;
    r[X86_EDX] = c->model->cpuid_features;
}
GENERIC(f_cpuid, i_cpuid)

/* Group 7 (0F 00): SLDT, STR, LLDT, LTR, VERR, VERW; protected mode only. */
CORE_FORCE_INLINE void i_selectors(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    unsigned width = mem ? 2 : size;   /* a register gets the selector zero-extended */
    x86_require_protected(c);
    switch (u->reg) {
    case 0:  rm_set(c, u, width, mem, c->s.ldtr.selector); break;
    case 1:  rm_set(c, u, width, mem, c->s.task.selector); break;
    case 2:  x86_load_ldt(c, (uint16_t)rm_get(c, u, 2, mem)); break;
    case 3:  x86_load_task_register(c, (uint16_t)rm_get(c, u, 2, mem)); break;
    default: flag_put(c, X86_FLAG_ZF, x86_verify(c, (uint16_t)rm_get(c, u, 2, mem), u->reg == 5));
             break;
    }
}
GENERIC(f_selectors, i_selectors)

/* LAR (0F 02) and LSL (0F 03): ZF tells whether the register was loaded. */
CORE_FORCE_INLINE void i_lar_lsl(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint16_t selector;
    uint32_t v;
    bool ok;
    x86_require_protected(c);
    selector = (uint16_t)rm_get(c, u, 2, mem);
    ok = (u->op & 0xFF) == 0x02 ? x86_load_access_rights(c, selector, &v)
                                : x86_load_limit(c, selector, &v);
    if (ok) {
        x86_reg_set(c, u->reg, size, v);
    }
    flag_put(c, X86_FLAG_ZF, ok);
}
GENERIC(f_lar_lsl, i_lar_lsl)

/* ARPL: raises the RPL of a selector to that of another. */
CORE_FORCE_INLINE void i_arpl(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    Rmw at;
    uint32_t dest, src;
    CORE_UNUSED(size);
    x86_require_protected(c);
    dest = rmw_get(c, u, 2, mem, &at);
    src = x86_reg_get(c, u->reg, 2);
    if ((dest & 3) < (src & 3)) {
        rmw_set(c, u, 2, mem, &at, (dest & ~3u) | (src & 3));
        flag_put(c, X86_FLAG_ZF, true);
    } else {
        flag_put(c, X86_FLAG_ZF, false);
    }
}
GENERIC(f_arpl, i_arpl)

CORE_FORCE_INLINE void i_clts(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(u);
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    x86_require_cpl0(c);
    c->s.cr[0] &= ~0x8u;
}
GENERIC(f_clts, i_clts)

/* WAIT and ESC. ESC raises #NM if EM or TS asks for it; WAIT raises #NM
 * with MP and TS. Without a 387 nothing answers ESC (FNSTSW leaves memory
 * as it was, which is how programs detect the absence of one); with one
 * it runs the instruction (x86_fpu.c). WAIT waits for nothing: the 387's
 * errors reach a PC through FERR and IRQ 13, or, on a 486 with CR0.NE, as
 * #MF at the next WAIT or ESC. */
CORE_FORCE_INLINE void i_fpu(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(size);
    if (u->op == 0x9B) {
        if ((c->s.cr[0] & 0xA) == 0xA) {
            x86_fault(c, X86_EXC_NM);
        }
        if (c->fpu_present && x86_fpu_error_pending(c)) {
            x86_fault(c, X86_EXC_MF);
        }
        return;
    }
    if (c->s.cr[0] & 0xC) {
        x86_fault(c, X86_EXC_NM);
    }
    if (c->fpu_present) {
        x86_fpu_execute(c, u, mem ? ea(u) : 0, mem);
    }
}
GENERIC(f_fpu, i_fpu)

CORE_FORCE_INLINE void i_hlt(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    CORE_UNUSED(u);
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    x86_require_cpl0(c);
    c->halted = true;
    x86_event_update(c);
}
GENERIC(f_hlt, i_hlt)

CORE_FORCE_INLINE void i_hle(X86Cpu *c, const X86Uop *u, unsigned size, bool mem)
{
    uint32_t linear = c->s.seg[X86_CS].base + c->start_eip;
    CORE_UNUSED(size);
    CORE_UNUSED(mem);
    if (linear < c->trap_first || linear > c->trap_last) {
        x86_fault(c, X86_EXC_UD);
    }
    x86_flags_sync(c);
    if (c->host.trap == NULL || c->host.trap(c->host.user, c, (uint16_t)u->imm) == X86_TRAP_STOP) {
        c->stop = X86_STOP_TRAP;
        x86_event_update(c);
    }
}
GENERIC(f_hle, i_hle)

static void raise_ud(X86Cpu *c, const X86Uop *u)
{
    CORE_UNUSED(u);
    x86_fault(c, X86_EXC_UD);
}

static void raise_gp(X86Cpu *c, const X86Uop *u)
{
    CORE_UNUSED(u);
    x86_fault(c, X86_EXC_GP);
}

/* ---- Choice of handlers ------------------------------------------------- */

/* Operand size of an opcode. */
enum { SZ_V, SZ_BIT0, SZ_B, SZ_W };

typedef struct OpExec {
    const Family *family;
    uint8_t       size;   /* SZ_* */
    uint8_t       end;    /* 0, END or JUMP */
} OpExec;

/* How an instruction ends its block (0: it does not). END: it may
 * transfer control, or needs a look before the next instruction runs.
 * JUMP: it always transfers control, even to the next instruction, which
 * empties the prefetch queue. */
enum { END = 1, JUMP = 2 };

#define TWO(n) (0x100 + (n))
#define ALU_ROW(n, name) \
    [n + 0] = { &f_##name##_eg, SZ_BIT0, 0 }, [n + 1] = { &f_##name##_eg, SZ_BIT0, 0 }, \
    [n + 2] = { &f_##name##_ge, SZ_BIT0, 0 }, [n + 3] = { &f_##name##_ge, SZ_BIT0, 0 }, \
    [n + 4] = { &f_##name##_ai, SZ_BIT0, 0 }, [n + 5] = { &f_##name##_ai, SZ_BIT0, 0 }
#define EIGHT(n, fam, sz, end) \
    [n + 0] = { fam, sz, end }, [n + 1] = { fam, sz, end }, [n + 2] = { fam, sz, end }, \
    [n + 3] = { fam, sz, end }, [n + 4] = { fam, sz, end }, [n + 5] = { fam, sz, end }, \
    [n + 6] = { fam, sz, end }, [n + 7] = { fam, sz, end }
#define CONDITIONS(n, kind, sz, end) \
    [n + 0] = { &f_##kind##0, sz, end },   [n + 1] = { &f_##kind##1, sz, end },   \
    [n + 2] = { &f_##kind##2, sz, end },   [n + 3] = { &f_##kind##3, sz, end },   \
    [n + 4] = { &f_##kind##4, sz, end },   [n + 5] = { &f_##kind##5, sz, end },   \
    [n + 6] = { &f_##kind##6, sz, end },   [n + 7] = { &f_##kind##7, sz, end },   \
    [n + 8] = { &f_##kind##8, sz, end },   [n + 9] = { &f_##kind##9, sz, end },   \
    [n + 10] = { &f_##kind##10, sz, end }, [n + 11] = { &f_##kind##11, sz, end }, \
    [n + 12] = { &f_##kind##12, sz, end }, [n + 13] = { &f_##kind##13, sz, end }, \
    [n + 14] = { &f_##kind##14, sz, end }, [n + 15] = { &f_##kind##15, sz, end }

/* Entries left empty are prefixes, groups resolved below, or invalid. */
static const OpExec OP_EXEC[512] = {
    ALU_ROW(0x00, add), ALU_ROW(0x08, or), ALU_ROW(0x10, adc), ALU_ROW(0x18, sbb),
    ALU_ROW(0x20, and), ALU_ROW(0x28, sub), ALU_ROW(0x30, xor), ALU_ROW(0x38, cmp),
    [0x06] = { &f_push_s, SZ_V, 0 }, [0x0E] = { &f_push_s, SZ_V, 0 },
    [0x16] = { &f_push_s, SZ_V, 0 }, [0x1E] = { &f_push_s, SZ_V, 0 },
    [0x07] = { &f_pop_s, SZ_V, 0 }, [0x17] = { &f_pop_s, SZ_V, 0 },
    [0x1F] = { &f_pop_s, SZ_V, 0 },
    [0x27] = { &f_bcd, SZ_B, 0 }, [0x2F] = { &f_bcd, SZ_B, 0 },
    [0x37] = { &f_bcd, SZ_B, 0 }, [0x3F] = { &f_bcd, SZ_B, 0 },
    EIGHT(0x40, &f_inc_r, SZ_V, 0), EIGHT(0x48, &f_dec_r, SZ_V, 0),
    EIGHT(0x50, &f_push_r, SZ_V, 0), EIGHT(0x58, &f_pop_r, SZ_V, 0),
    [0x60] = { &f_pusha, SZ_V, 0 }, [0x61] = { &f_popa, SZ_V, 0 },
    [0x62] = { &f_bound, SZ_V, 0 }, [0x63] = { &f_arpl, SZ_W, 0 },
    [0x68] = { &f_push_i, SZ_V, 0 }, [0x6A] = { &f_push_i, SZ_V, 0 },
    [0x69] = { &f_imul3, SZ_V, 0 }, [0x6B] = { &f_imul3, SZ_V, 0 },
    [0x6C] = { &f_ins, SZ_BIT0, 0 }, [0x6D] = { &f_ins, SZ_BIT0, 0 },
    [0x6E] = { &f_outs, SZ_BIT0, 0 }, [0x6F] = { &f_outs, SZ_BIT0, 0 },
    CONDITIONS(0x70, jcc, SZ_V, END),
    [0x84] = { &f_test_eg, SZ_BIT0, 0 }, [0x85] = { &f_test_eg, SZ_BIT0, 0 },
    [0x86] = { &f_xchg, SZ_BIT0, 0 }, [0x87] = { &f_xchg, SZ_BIT0, 0 },
    [0x88] = { &f_mov_eg, SZ_BIT0, 0 }, [0x89] = { &f_mov_eg, SZ_BIT0, 0 },
    [0x8A] = { &f_mov_ge, SZ_BIT0, 0 }, [0x8B] = { &f_mov_ge, SZ_BIT0, 0 },
    [0x8C] = { &f_mov_es, SZ_V, 0 }, [0x8D] = { &f_lea, SZ_V, 0 },
    [0x8E] = { &f_mov_se, SZ_W, 0 }, [0x8F] = { &f_pop_e, SZ_V, 0 },
    [0x90] = { &f_nop, SZ_V, 0 }, [0x91] = { &f_xchg_a, SZ_V, 0 },
    [0x92] = { &f_xchg_a, SZ_V, 0 }, [0x93] = { &f_xchg_a, SZ_V, 0 },
    [0x94] = { &f_xchg_a, SZ_V, 0 }, [0x95] = { &f_xchg_a, SZ_V, 0 },
    [0x96] = { &f_xchg_a, SZ_V, 0 }, [0x97] = { &f_xchg_a, SZ_V, 0 },
    [0x98] = { &f_convert, SZ_V, 0 }, [0x99] = { &f_convert, SZ_V, 0 },
    [0x9A] = { &f_far_direct, SZ_V, JUMP }, [0x9B] = { &f_fpu, SZ_V, 0 },
    [0x9C] = { &f_pushf, SZ_V, 0 }, [0x9D] = { &f_popf, SZ_V, END },
    [0x9E] = { &f_flag_op, SZ_B, 0 }, [0x9F] = { &f_flag_op, SZ_B, 0 },
    [0xA0] = { &f_mov_ao, SZ_BIT0, 0 }, [0xA1] = { &f_mov_ao, SZ_BIT0, 0 },
    [0xA2] = { &f_mov_oa, SZ_BIT0, 0 }, [0xA3] = { &f_mov_oa, SZ_BIT0, 0 },
    [0xA4] = { &f_movs, SZ_BIT0, 0 }, [0xA5] = { &f_movs, SZ_BIT0, 0 },
    [0xA6] = { &f_cmps, SZ_BIT0, 0 }, [0xA7] = { &f_cmps, SZ_BIT0, 0 },
    [0xA8] = { &f_test_ai, SZ_BIT0, 0 }, [0xA9] = { &f_test_ai, SZ_BIT0, 0 },
    [0xAA] = { &f_stos, SZ_BIT0, 0 }, [0xAB] = { &f_stos, SZ_BIT0, 0 },
    [0xAC] = { &f_lods, SZ_BIT0, 0 }, [0xAD] = { &f_lods, SZ_BIT0, 0 },
    [0xAE] = { &f_scas, SZ_BIT0, 0 }, [0xAF] = { &f_scas, SZ_BIT0, 0 },
    EIGHT(0xB0, &f_mov_ri, SZ_B, 0), EIGHT(0xB8, &f_mov_ri, SZ_V, 0),
    [0xC2] = { &f_ret, SZ_V, JUMP }, [0xC3] = { &f_ret, SZ_V, JUMP },
    [0xC4] = { &f_load_far, SZ_V, 0 }, [0xC5] = { &f_load_far, SZ_V, 0 },
    [0xC6] = { &f_mov_ei, SZ_BIT0, 0 }, [0xC7] = { &f_mov_ei, SZ_BIT0, 0 },
    [0xC8] = { &f_enter, SZ_V, 0 }, [0xC9] = { &f_leave, SZ_V, 0 },
    [0xCA] = { &f_retf, SZ_V, JUMP }, [0xCB] = { &f_retf, SZ_V, JUMP },
    [0xCC] = { &f_int, SZ_V, JUMP }, [0xCD] = { &f_int, SZ_V, JUMP },
    [0xCE] = { &f_int, SZ_V, END }, [0xCF] = { &f_iret, SZ_V, JUMP },
    [0xD4] = { &f_bcd, SZ_B, 0 }, [0xD5] = { &f_bcd, SZ_B, 0 },
    [0xD6] = { &f_salc, SZ_B, 0 }, [0xD7] = { &f_xlat, SZ_B, 0 },
    EIGHT(0xD8, &f_fpu, SZ_V, 0),
    [0xE0] = { &f_loop, SZ_V, END }, [0xE1] = { &f_loop, SZ_V, END },
    [0xE2] = { &f_loop, SZ_V, END }, [0xE3] = { &f_jcxz, SZ_V, END },
    [0xE4] = { &f_in, SZ_BIT0, 0 }, [0xE5] = { &f_in, SZ_BIT0, 0 },
    [0xE6] = { &f_out, SZ_BIT0, 0 }, [0xE7] = { &f_out, SZ_BIT0, 0 },
    [0xE8] = { &f_call, SZ_V, JUMP }, [0xE9] = { &f_jmp, SZ_V, JUMP },
    [0xEA] = { &f_far_direct, SZ_V, JUMP }, [0xEB] = { &f_jmp, SZ_V, JUMP },
    [0xEC] = { &f_in, SZ_BIT0, 0 }, [0xED] = { &f_in, SZ_BIT0, 0 },
    [0xEE] = { &f_out, SZ_BIT0, 0 }, [0xEF] = { &f_out, SZ_BIT0, 0 },
    [0xF1] = { &f_int, SZ_V, JUMP }, [0xF4] = { &f_hlt, SZ_V, END },
    [0xF5] = { &f_flag_op, SZ_V, 0 },
    [0xF8] = { &f_flag_op, SZ_V, 0 }, [0xF9] = { &f_flag_op, SZ_V, 0 },
    [0xFA] = { &f_flag_op, SZ_V, 0 }, [0xFB] = { &f_flag_op, SZ_V, 0 },
    [0xFC] = { &f_flag_op, SZ_V, 0 }, [0xFD] = { &f_flag_op, SZ_V, 0 },
    /* groups: the size here, the family in GROUP_EXEC */
    [0x80] = { NULL, SZ_B, 0 }, [0x81] = { NULL, SZ_V, 0 },
    [0x82] = { NULL, SZ_B, 0 }, [0x83] = { NULL, SZ_V, 0 },
    [0xC0] = { NULL, SZ_B, 0 }, [0xC1] = { NULL, SZ_V, 0 },
    [0xD0] = { NULL, SZ_B, 0 }, [0xD1] = { NULL, SZ_V, 0 },
    [0xD2] = { NULL, SZ_B, 0 }, [0xD3] = { NULL, SZ_V, 0 },
    [0xF6] = { NULL, SZ_B, 0 }, [0xF7] = { NULL, SZ_V, 0 },
    [0xFE] = { NULL, SZ_B, 0 }, [0xFF] = { NULL, SZ_V, 0 },
    [TWO(0x00)] = { NULL, SZ_V, 0 }, [TWO(0x01)] = { NULL, SZ_V, 0 },
    [TWO(0x02)] = { &f_lar_lsl, SZ_V, 0 }, [TWO(0x03)] = { &f_lar_lsl, SZ_V, 0 },
    [TWO(0x06)] = { &f_clts, SZ_V, 0 },
    [TWO(0x08)] = { &f_cache, SZ_V, 0 }, [TWO(0x09)] = { &f_cache, SZ_V, 0 },
    [TWO(0x20)] = { &f_mov_cr, SZ_V, END }, [TWO(0x21)] = { &f_mov_cr, SZ_V, 0 },
    [TWO(0x22)] = { &f_mov_cr, SZ_V, END }, [TWO(0x23)] = { &f_mov_cr, SZ_V, 0 },
    [TWO(0x24)] = { &f_mov_cr, SZ_V, 0 }, [TWO(0x26)] = { &f_mov_cr, SZ_V, 0 },
    [TWO(0x3F)] = { &f_hle, SZ_V, END },
    CONDITIONS(TWO(0x80), jcc, SZ_V, END),
    CONDITIONS(TWO(0x90), setcc, SZ_B, 0),
    [TWO(0xA0)] = { &f_push_s, SZ_V, 0 }, [TWO(0xA8)] = { &f_push_s, SZ_V, 0 },
    [TWO(0xA1)] = { &f_pop_s, SZ_V, 0 }, [TWO(0xA9)] = { &f_pop_s, SZ_V, 0 },
    [TWO(0xA2)] = { &f_cpuid, SZ_V, 0 },
    [TWO(0xB0)] = { &f_cmpxchg, SZ_BIT0, 0 }, [TWO(0xB1)] = { &f_cmpxchg, SZ_BIT0, 0 },
    [TWO(0xC0)] = { &f_xadd, SZ_BIT0, 0 }, [TWO(0xC1)] = { &f_xadd, SZ_BIT0, 0 },
    EIGHT(TWO(0xC8), &f_bswap, SZ_V, 0),
    [TWO(0xA3)] = { &f_bt_r, SZ_V, 0 }, [TWO(0xAB)] = { &f_bt_r, SZ_V, 0 },
    [TWO(0xB3)] = { &f_bt_r, SZ_V, 0 }, [TWO(0xBB)] = { &f_bt_r, SZ_V, 0 },
    [TWO(0xA4)] = { &f_shld_i, SZ_V, 0 }, [TWO(0xA5)] = { &f_shld_cl, SZ_V, 0 },
    [TWO(0xAC)] = { &f_shrd_i, SZ_V, 0 }, [TWO(0xAD)] = { &f_shrd_cl, SZ_V, 0 },
    [TWO(0xAF)] = { &f_imul2, SZ_V, 0 },
    [TWO(0xB2)] = { &f_load_far, SZ_V, 0 }, [TWO(0xB4)] = { &f_load_far, SZ_V, 0 },
    [TWO(0xB5)] = { &f_load_far, SZ_V, 0 },
    [TWO(0xB6)] = { &f_movzx_b, SZ_V, 0 }, [TWO(0xB7)] = { &f_movzx_w, SZ_V, 0 },
    [TWO(0xBE)] = { &f_movsx_b, SZ_V, 0 }, [TWO(0xBF)] = { &f_movsx_w, SZ_V, 0 },
    [TWO(0xBA)] = { NULL, SZ_V, 0 },
    [TWO(0xBC)] = { &f_bit_scan, SZ_V, 0 }, [TWO(0xBD)] = { &f_bit_scan, SZ_V, 0 },
};

/* Families of group entries (the size comes from the primary opcode). */
static const OpExec GROUP_EXEC[X86_OPMAP_GROUPS][8] = {
    [1] = { { &f_add_ei, 0, 0 }, { &f_or_ei, 0, 0 }, { &f_adc_ei, 0, 0 }, { &f_sbb_ei, 0, 0 },
            { &f_and_ei, 0, 0 }, { &f_sub_ei, 0, 0 }, { &f_xor_ei, 0, 0 },
            { &f_cmp_ei, 0, 0 } },
    [2] = { { &f_rol_i, 0, 0 }, { &f_ror_i, 0, 0 }, { &f_rcl_i, 0, 0 }, { &f_rcr_i, 0, 0 },
            { &f_shl_i, 0, 0 }, { &f_shr_i, 0, 0 }, { &f_sal_i, 0, 0 }, { &f_sar_i, 0, 0 } },
    [3] = { { &f_test_ei, 0, 0 }, { &f_test_ei, 0, 0 }, { &f_not, 0, 0 }, { &f_neg, 0, 0 },
            { &f_mul, 0, 0 }, { &f_imul1, 0, 0 }, { &f_div, 0, 0 }, { &f_idiv, 0, 0 } },
    [4] = { { &f_test_ei, 0, 0 }, { &f_test_ei, 0, 0 }, { &f_not, 0, 0 }, { &f_neg, 0, 0 },
            { &f_mul, 0, 0 }, { &f_imul1, 0, 0 }, { &f_div, 0, 0 }, { &f_idiv, 0, 0 } },
    [5] = { { &f_inc_rm, 0, 0 }, { &f_dec_rm, 0, 0 } },
    [6] = { { &f_inc_rm, 0, 0 }, { &f_dec_rm, 0, 0 }, { &f_call_e, 0, JUMP },
            { &f_far_indirect, 0, JUMP }, { &f_jmp_e, 0, JUMP }, { &f_far_indirect, 0, JUMP },
            { &f_push_e, 0, 0 } },
    [7] = { { &f_selectors, 0, 0 }, { &f_selectors, 0, 0 }, { &f_selectors, 0, 0 },
            { &f_selectors, 0, 0 }, { &f_selectors, 0, 0 }, { &f_selectors, 0, 0 } },
    [8] = { { &f_tables, 0, 0 }, { &f_tables, 0, 0 }, { &f_tables, 0, 0 },
            { &f_tables, 0, 0 }, { &f_tables, 0, 0 }, { NULL, 0, 0 }, { &f_tables, 0, END },
            { &f_tables, 0, END } },
    [9] = { { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 }, { NULL, 0, 0 },
            { &f_bt_i, 0, 0 }, { &f_bt_i, 0, 0 }, { &f_bt_i, 0, 0 }, { &f_bt_i, 0, 0 } },
};

/* Group 2 with the count in CL (D2, D3). */
static const OpExec SHIFT_CL_EXEC[8] = {
    { &f_rol_cl, 0, 0 }, { &f_ror_cl, 0, 0 }, { &f_rcl_cl, 0, 0 }, { &f_rcr_cl, 0, 0 },
    { &f_shl_cl, 0, 0 }, { &f_shr_cl, 0, 0 }, { &f_sal_cl, 0, 0 }, { &f_sar_cl, 0, 0 },
};

void x86_uop_fault(X86Uop *u, unsigned vector)
{
    memset(u, 0, sizeof(*u));
    u->fn = vector == X86_EXC_UD ? raise_ud : raise_gp;
    u->flags = X86_UOP_END;
}

void x86_uop_build(X86Cpu *c, const X86Insn *in, X86Uop *u)
{
    const OpExec *e = &OP_EXEC[in->op];
    unsigned size_kind = e->size;
    unsigned size;
    bool mem = in->has_modrm && in->mod != 3;
    if (!x86_insn_invalid(in) && e->family == NULL && in->has_modrm) {
        unsigned group = c->decoder.op[in->op].group;
        e = (in->op == 0xD2 || in->op == 0xD3) ? &SHIFT_CL_EXEC[in->reg]
                                               : &GROUP_EXEC[group][in->reg];
    }
    memset(u, 0, sizeof(*u));
    if (x86_insn_invalid(in) || e->family == NULL) {
        u->fn = raise_ud;
        u->length = in->length;
        u->flags = X86_UOP_END;
        return;
    }
    switch (size_kind) {
    case SZ_B:    size = 1; break;
    case SZ_W:    size = 2; break;
    case SZ_BIT0: size = (in->op & 1) ? (in->op32 ? 4 : 2) : 1; break;
    default:      size = in->op32 ? 4 : 2; break;
    }
    u->fn = e->family->h[size >> 1][mem ? 1 : 0];   /* 1, 2, 4 -> 0, 1, 2 */
    u->base = in->base == X86_NO_REG ? &c->zero : &c->s.regs[in->base];
    u->index = in->index == X86_NO_REG ? &c->zero : &c->s.regs[in->index];
    u->disp = in->op >= 0xA0 && in->op <= 0xA3 ? in->imm : in->disp;
    u->imm = in->imm & x86_mask(size);
    if (in->op == 0xD0 || in->op == 0xD1) {
        u->imm = 1;
    }
    u->imm2 = (uint16_t)in->imm2;
    u->amask = in->addr32 ? 0xFFFFFFFFu : 0xFFFF;
    u->op = in->op;
    u->length = in->length;
    u->cycles = in->def->cycles[c->decoder.model][mem ? 1 : 0];
    u->reg = in->reg;
    u->rm = in->rm;
    u->scale = in->scale;
    u->seg = in->seg;
    u->size = (uint8_t)size;
    u->flags = (uint8_t)((mem ? X86_UOP_MEM : 0) | (in->op32 ? X86_UOP_OP32 : 0) |
                         (in->addr32 ? X86_UOP_ADDR32 : 0) |
                         ((in->prefixes & X86_PREFIX_REP) ? X86_UOP_REP : 0) |
                         ((in->prefixes & X86_PREFIX_REPNE) ? X86_UOP_REPNE : 0) |
                         (e->end != 0 ? X86_UOP_END : 0) |
                         (e->end == JUMP ? X86_UOP_JUMP : 0));
}
