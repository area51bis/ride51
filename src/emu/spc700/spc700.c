/*
 * emu/spc700/spc700.c - The SPC700's CPU core (spc700.h).
 *
 * Each instruction is its addressing mode's sequence of cycles (a helper
 * a mode) with its operation (an ALU function a helper takes); the
 * sequences are the chip's as SingleStepTests' vectors record them
 * (test_spc700).
 */
#include "emu/spc700/spc700.h"

#include <string.h>

/* ---- Cycles --------------------------------------------------------------------- */

static bool trapped(unsigned kind, uint16_t address)
{
    switch (kind) {
    case SPC700_TRAP_NONE: return false;
    case SPC700_TRAP_IO:   return (address & 0xF0u) == 0xF0u;
    case SPC700_TRAP_ROM:  return (address & 0xC0u) == 0xC0u;
    default:               return true;
    }
}

CORE_INLINE uint8_t rd(Spc700 *c, uint16_t address)
{
    unsigned kind = c->trap_read[address >> 8];
    if (kind != SPC700_TRAP_NONE && trapped(kind, address)) {
        return c->bus.read(c->bus.user, c, address);
    }
    c->t += c->ram_cycle;
    return c->ram[address];
}

CORE_INLINE void wr(Spc700 *c, uint16_t address, uint8_t value)
{
    unsigned kind = c->trap_write[address >> 8];
    if (kind != SPC700_TRAP_NONE && trapped(kind, address)) {
        c->bus.write(c->bus.user, c, address, value);
        return;
    }
    c->t += c->ram_cycle;
    c->ram[address] = value;
}

CORE_INLINE void idle(Spc700 *c)
{
    c->t += c->idle_cycle;
}

CORE_INLINE uint8_t fetch(Spc700 *c)
{
    return rd(c, c->r.pc++);
}

CORE_INLINE uint16_t fetch16(Spc700 *c)
{
    uint16_t lo = fetch(c);
    return (uint16_t)(lo | fetch(c) << 8);
}

/* The direct page's address `a` (0000h or 0100h by P). */
CORE_INLINE uint16_t dp(const Spc700 *c, unsigned a)
{
    return (uint16_t)((c->r.psw & SPC700_FLAG_P) << 3 | (a & 0xFFu));
}

CORE_INLINE uint8_t load(Spc700 *c, unsigned a)
{
    return rd(c, dp(c, a));
}

CORE_INLINE void store(Spc700 *c, unsigned a, uint8_t value)
{
    wr(c, dp(c, a), value);
}

CORE_INLINE void push(Spc700 *c, uint8_t value)
{
    wr(c, (uint16_t)(0x100u | c->r.sp--), value);
}

CORE_INLINE uint8_t pull(Spc700 *c)
{
    return rd(c, (uint16_t)(0x100u | ++c->r.sp));
}

/* ---- Flags and the ALU ------------------------------------------------------------ */

CORE_INLINE void set(Spc700 *c, unsigned flag, bool on)
{
    c->r.psw = (uint8_t)(on ? c->r.psw | flag : c->r.psw & ~flag);
}

CORE_INLINE bool flag(const Spc700 *c, unsigned f)
{
    return (c->r.psw & f) != 0;
}

CORE_INLINE uint8_t nz(Spc700 *c, uint8_t v)
{
    c->r.psw = (uint8_t)((c->r.psw & ~(SPC700_FLAG_N | SPC700_FLAG_Z)) | (v & 0x80u) |
                         (v == 0 ? SPC700_FLAG_Z : 0u));
    return v;
}

typedef uint8_t (*Alu)(Spc700 *c, uint8_t x, uint8_t y);
typedef uint8_t (*Shift)(Spc700 *c, uint8_t x);
typedef uint16_t (*AluWord)(Spc700 *c, uint16_t x, uint16_t y);

static uint8_t op_adc(Spc700 *c, uint8_t x, uint8_t y)
{
    unsigned z = (unsigned)x + y + (c->r.psw & SPC700_FLAG_C);
    set(c, SPC700_FLAG_C, z > 0xFFu);
    set(c, SPC700_FLAG_H, ((x ^ y ^ z) & 0x10u) != 0);
    set(c, SPC700_FLAG_V, (~(x ^ y) & (x ^ z) & 0x80u) != 0);
    return nz(c, (uint8_t)z);
}

static uint8_t op_sbc(Spc700 *c, uint8_t x, uint8_t y)
{
    return op_adc(c, x, (uint8_t)~y);
}

static uint8_t op_and(Spc700 *c, uint8_t x, uint8_t y) { return nz(c, x & y); }
static uint8_t op_or(Spc700 *c, uint8_t x, uint8_t y)  { return nz(c, x | y); }
static uint8_t op_eor(Spc700 *c, uint8_t x, uint8_t y) { return nz(c, x ^ y); }

static uint8_t op_ld(Spc700 *c, uint8_t x, uint8_t y)
{
    CORE_UNUSED(x);
    return nz(c, y);
}

static uint8_t op_cmp(Spc700 *c, uint8_t x, uint8_t y)
{
    set(c, SPC700_FLAG_C, x >= y);
    nz(c, (uint8_t)(x - y));
    return x;
}

static uint8_t op_asl(Spc700 *c, uint8_t x)
{
    set(c, SPC700_FLAG_C, (x & 0x80u) != 0);
    return nz(c, (uint8_t)(x << 1));
}

static uint8_t op_lsr(Spc700 *c, uint8_t x)
{
    set(c, SPC700_FLAG_C, (x & 1u) != 0);
    return nz(c, (uint8_t)(x >> 1));
}

static uint8_t op_rol(Spc700 *c, uint8_t x)
{
    unsigned carry = c->r.psw & SPC700_FLAG_C;
    set(c, SPC700_FLAG_C, (x & 0x80u) != 0);
    return nz(c, (uint8_t)(x << 1 | carry));
}

static uint8_t op_ror(Spc700 *c, uint8_t x)
{
    unsigned carry = c->r.psw & SPC700_FLAG_C;
    set(c, SPC700_FLAG_C, (x & 1u) != 0);
    return nz(c, (uint8_t)(carry << 7 | x >> 1));
}

static uint8_t op_inc(Spc700 *c, uint8_t x) { return nz(c, (uint8_t)(x + 1u)); }
static uint8_t op_dec(Spc700 *c, uint8_t x) { return nz(c, (uint8_t)(x - 1u)); }

static void nz16(Spc700 *c, uint16_t v)
{
    set(c, SPC700_FLAG_N, (v & 0x8000u) != 0);
    set(c, SPC700_FLAG_Z, v == 0);
}

static uint16_t op_adw(Spc700 *c, uint16_t x, uint16_t y)
{
    uint16_t z;
    set(c, SPC700_FLAG_C, false);
    z = op_adc(c, (uint8_t)x, (uint8_t)y);
    z = (uint16_t)(z | op_adc(c, (uint8_t)(x >> 8), (uint8_t)(y >> 8)) << 8);
    set(c, SPC700_FLAG_Z, z == 0);
    return z;
}

static uint16_t op_sbw(Spc700 *c, uint16_t x, uint16_t y)
{
    uint16_t z;
    set(c, SPC700_FLAG_C, true);
    z = op_sbc(c, (uint8_t)x, (uint8_t)y);
    z = (uint16_t)(z | op_sbc(c, (uint8_t)(x >> 8), (uint8_t)(y >> 8)) << 8);
    set(c, SPC700_FLAG_Z, z == 0);
    return z;
}

static uint16_t op_cpw(Spc700 *c, uint16_t x, uint16_t y)
{
    set(c, SPC700_FLAG_C, x >= y);
    nz16(c, (uint16_t)(x - y));
    return x;
}

static uint16_t op_ldw(Spc700 *c, uint16_t x, uint16_t y)
{
    CORE_UNUSED(x);
    nz16(c, y);
    return y;
}

CORE_INLINE uint16_t ya(const Spc700 *c)
{
    return (uint16_t)(c->r.y << 8 | c->r.a);
}

CORE_INLINE void set_ya(Spc700 *c, uint16_t v)
{
    c->r.a = (uint8_t)v;
    c->r.y = (uint8_t)(v >> 8);
}

/* ---- Addressing modes ------------------------------------------------------------- */

CORE_INLINE void direct_read(Spc700 *c, Alu op, uint8_t *target)
{
    uint8_t a = fetch(c);
    *target = op(c, *target, load(c, a));
}

CORE_INLINE void direct_indexed_read(Spc700 *c, Alu op, uint8_t *target, uint8_t index)
{
    uint8_t a = fetch(c);
    idle(c);
    *target = op(c, *target, load(c, a + index));
}

CORE_INLINE void absolute_read(Spc700 *c, Alu op, uint8_t *target)
{
    uint16_t a = fetch16(c);
    *target = op(c, *target, rd(c, a));
}

CORE_INLINE void absolute_indexed_read(Spc700 *c, Alu op, uint8_t index)
{
    uint16_t a = fetch16(c);
    idle(c);
    c->r.a = op(c, c->r.a, rd(c, (uint16_t)(a + index)));
}

CORE_INLINE void immediate_read(Spc700 *c, Alu op, uint8_t *target)
{
    *target = op(c, *target, fetch(c));
}

CORE_INLINE void indirect_x_read(Spc700 *c, Alu op)
{
    rd(c, c->r.pc);
    c->r.a = op(c, c->r.a, load(c, c->r.x));
}

CORE_INLINE void indexed_indirect_read(Spc700 *c, Alu op)
{
    uint8_t p = fetch(c);
    uint16_t a;
    idle(c);
    a = load(c, (uint8_t)(p + c->r.x));
    a = (uint16_t)(a | load(c, (uint8_t)(p + c->r.x + 1u)) << 8);
    c->r.a = op(c, c->r.a, rd(c, a));
}

CORE_INLINE void indirect_indexed_read(Spc700 *c, Alu op)
{
    uint8_t p = fetch(c);
    uint16_t a;
    idle(c);
    a = load(c, p);
    a = (uint16_t)(a | load(c, (uint8_t)(p + 1u)) << 8);
    c->r.a = op(c, c->r.a, rd(c, (uint16_t)(a + c->r.y)));
}

CORE_INLINE void direct_direct_modify(Spc700 *c, Alu op, bool compare)
{
    uint8_t source = fetch(c), rhs = load(c, source), target, lhs;
    target = fetch(c);
    lhs = op(c, load(c, target), rhs);
    if (compare) {
        idle(c);
    } else {
        store(c, target, lhs);
    }
}

CORE_INLINE void direct_immediate_modify(Spc700 *c, Alu op, bool compare)
{
    uint8_t immediate = fetch(c), a = fetch(c);
    uint8_t v = op(c, load(c, a), immediate);
    if (compare) {
        idle(c);
    } else {
        store(c, a, v);
    }
}

CORE_INLINE void indirect_x_indirect_y(Spc700 *c, Alu op, bool compare)
{
    uint8_t rhs, lhs;
    rd(c, c->r.pc);
    rhs = load(c, c->r.y);
    lhs = op(c, load(c, c->r.x), rhs);
    if (compare) {
        idle(c);
    } else {
        store(c, c->r.x, lhs);
    }
}

CORE_INLINE void direct_modify(Spc700 *c, Shift op)
{
    uint8_t a = fetch(c);
    store(c, a, op(c, load(c, a)));
}

CORE_INLINE void direct_indexed_modify(Spc700 *c, Shift op)
{
    uint8_t a = fetch(c);
    idle(c);
    a = (uint8_t)(a + c->r.x);
    store(c, a, op(c, load(c, a)));
}

CORE_INLINE void absolute_modify(Spc700 *c, Shift op)
{
    uint16_t a = fetch16(c);
    wr(c, a, op(c, rd(c, a)));
}

CORE_INLINE void implied_modify(Spc700 *c, Shift op, uint8_t *target)
{
    rd(c, c->r.pc);
    *target = op(c, *target);
}

CORE_INLINE void direct_write(Spc700 *c, uint8_t value)
{
    uint8_t a = fetch(c);
    load(c, a);
    store(c, a, value);
}

CORE_INLINE void direct_indexed_write(Spc700 *c, uint8_t value, uint8_t index)
{
    uint8_t a = fetch(c);
    idle(c);
    a = (uint8_t)(a + index);
    load(c, a);
    store(c, a, value);
}

CORE_INLINE void absolute_write(Spc700 *c, uint8_t value)
{
    uint16_t a = fetch16(c);
    rd(c, a);
    wr(c, a, value);
}

CORE_INLINE void absolute_indexed_write(Spc700 *c, uint8_t index)
{
    uint16_t a = fetch16(c);
    idle(c);
    a = (uint16_t)(a + index);
    rd(c, a);
    wr(c, a, c->r.a);
}

CORE_INLINE void indirect_x_write(Spc700 *c, uint8_t value)
{
    rd(c, c->r.pc);
    load(c, c->r.x);
    store(c, c->r.x, value);
}

CORE_INLINE void indexed_indirect_write(Spc700 *c, uint8_t value)
{
    uint8_t p = fetch(c);
    uint16_t a;
    idle(c);
    a = load(c, (uint8_t)(p + c->r.x));
    a = (uint16_t)(a | load(c, (uint8_t)(p + c->r.x + 1u)) << 8);
    rd(c, a);
    wr(c, a, value);
}

CORE_INLINE void indirect_indexed_write(Spc700 *c, uint8_t value)
{
    uint8_t p = fetch(c);
    uint16_t a = load(c, p);
    a = (uint16_t)(a | load(c, (uint8_t)(p + 1u)) << 8);
    idle(c);
    a = (uint16_t)(a + c->r.y);
    rd(c, a);
    wr(c, a, value);
}

CORE_INLINE void direct_read_word(Spc700 *c, AluWord op, bool idles)
{
    uint8_t a = fetch(c);
    uint16_t v = load(c, a);
    if (idles) {
        idle(c);
    }
    v = (uint16_t)(v | load(c, (uint8_t)(a + 1u)) << 8);
    set_ya(c, op(c, ya(c), v));
}

CORE_INLINE void direct_modify_word(Spc700 *c, int adjust)
{
    uint8_t a = fetch(c);
    uint16_t v = (uint16_t)(load(c, a) + adjust);
    store(c, a, (uint8_t)v);
    v = (uint16_t)(v + (load(c, (uint8_t)(a + 1u)) << 8));
    store(c, (uint8_t)(a + 1u), (uint8_t)(v >> 8));
    nz16(c, v);
}

CORE_INLINE void branch_to(Spc700 *c, uint8_t displacement)
{
    idle(c);
    idle(c);
    c->r.pc = (uint16_t)(c->r.pc + (int8_t)displacement);
}

CORE_INLINE void branch(Spc700 *c, bool take)
{
    uint8_t d = fetch(c);
    if (take) {
        branch_to(c, d);
    }
}

/* BBS, BBC (`bit` of the direct byte `match`ing), CBNE (`compare`: A not equal). */
CORE_INLINE void branch_direct(Spc700 *c, unsigned bit, bool match, bool compare)
{
    uint8_t a = fetch(c), v = load(c, a), d;
    idle(c);
    d = fetch(c);
    if (compare ? c->r.a != v : (((v >> bit) & 1u) != 0) == match) {
        branch_to(c, d);
    }
}

CORE_INLINE void absolute_bit_set(Spc700 *c, unsigned bit, bool on)
{
    uint8_t a = fetch(c), v = load(c, a);
    v = (uint8_t)(on ? v | 1u << bit : v & ~(1u << bit));
    store(c, a, v);
}

static void absolute_bit_modify(Spc700 *c, unsigned mode)
{
    uint16_t a = fetch16(c);
    unsigned bit = a >> 13;
    bool carry = flag(c, SPC700_FLAG_C), on;
    uint8_t v;
    a &= 0x1FFFu;
    v = rd(c, a);
    on = ((v >> bit) & 1u) != 0;
    switch (mode) {
    case 0: idle(c); carry = carry || on; break;      /* OR1 C, m.b */
    case 1: idle(c); carry = carry || !on; break;     /* OR1 C, /m.b */
    case 2: carry = carry && on; break;               /* AND1 C, m.b */
    case 3: carry = carry && !on; break;              /* AND1 C, /m.b */
    case 4: idle(c); carry = carry != on; break;      /* EOR1 C, m.b */
    case 5: carry = on; break;                        /* MOV1 C, m.b */
    case 6:                                           /* MOV1 m.b, C */
        idle(c);
        wr(c, a, (uint8_t)(carry ? v | 1u << bit : v & ~(1u << bit)));
        break;
    default:                                          /* NOT1 m.b */
        wr(c, a, (uint8_t)(v ^ 1u << bit));
        break;
    }
    set(c, SPC700_FLAG_C, carry);
}

static void call_to(Spc700 *c, uint16_t target, unsigned idles_after)
{
    push(c, (uint8_t)(c->r.pc >> 8));
    push(c, (uint8_t)c->r.pc);
    while (idles_after-- > 0) {
        idle(c);
    }
    c->r.pc = target;
}

static void call_table(Spc700 *c, unsigned vector)
{
    uint16_t a = (uint16_t)(0xFFDEu - (vector << 1)), pc;
    rd(c, c->r.pc);
    idle(c);
    call_to(c, c->r.pc, 1);
    pc = rd(c, a);
    c->r.pc = (uint16_t)(pc | rd(c, (uint16_t)(a + 1u)) << 8);
}

static void brk(Spc700 *c)
{
    uint16_t pc;
    rd(c, c->r.pc);
    push(c, (uint8_t)(c->r.pc >> 8));
    push(c, (uint8_t)c->r.pc);
    push(c, c->r.psw);
    idle(c);
    pc = rd(c, 0xFFDEu);
    c->r.pc = (uint16_t)(pc | rd(c, 0xFFDFu) << 8);
    c->r.psw = (uint8_t)((c->r.psw & ~SPC700_FLAG_I) | SPC700_FLAG_B);
}

static void divide(Spc700 *c)
{
    unsigned i, v = ya(c), x = c->r.x, y = c->r.y;
    rd(c, c->r.pc);
    for (i = 0; i < 10u; i++) {
        idle(c);
    }
    set(c, SPC700_FLAG_H, (y & 15u) >= (x & 15u));
    set(c, SPC700_FLAG_V, y >= x);
    if (y < x << 1) {   /* the quotient fits 9 bits */
        c->r.a = (uint8_t)(v / x);
        c->r.y = (uint8_t)(v % x);
    } else {            /* the chip's own result past that */
        c->r.a = (uint8_t)(255u - (v - (x << 9)) / (256u - x));
        c->r.y = (uint8_t)(x + (v - (x << 9)) % (256u - x));
    }
    nz(c, c->r.a);
}

static void multiply(Spc700 *c)
{
    unsigned i, v = (unsigned)c->r.y * c->r.a;
    rd(c, c->r.pc);
    for (i = 0; i < 7u; i++) {
        idle(c);
    }
    c->r.a = (uint8_t)v;
    c->r.y = (uint8_t)(v >> 8);
    nz(c, c->r.y);
}

static void decimal_adjust(Spc700 *c, bool add)
{
    unsigned a = c->r.a;
    rd(c, c->r.pc);
    idle(c);
    if (add) {
        if (flag(c, SPC700_FLAG_C) || a > 0x99u) {
            a += 0x60u;
            set(c, SPC700_FLAG_C, true);
        }
        if (flag(c, SPC700_FLAG_H) || (a & 15u) > 9u) {
            a += 6u;
        }
    } else {
        if (!flag(c, SPC700_FLAG_C) || a > 0x99u) {
            a -= 0x60u;
            set(c, SPC700_FLAG_C, false);
        }
        if (!flag(c, SPC700_FLAG_H) || (a & 15u) > 9u) {
            a -= 6u;
        }
    }
    c->r.a = nz(c, (uint8_t)a);
}

static void test_set_bits(Spc700 *c, bool on)
{
    uint16_t a = fetch16(c);
    uint8_t v = rd(c, a);
    nz(c, (uint8_t)(c->r.a - v));
    rd(c, a);
    wr(c, a, (uint8_t)(on ? v | c->r.a : v & ~c->r.a));
}

static void transfer(Spc700 *c, uint8_t from, uint8_t *to, bool flags)
{
    rd(c, c->r.pc);
    *to = from;
    if (flags) {
        nz(c, from);
    }
}

static void pull_to(Spc700 *c, uint8_t *to)
{
    rd(c, c->r.pc);
    idle(c);
    *to = pull(c);
}

static void push_from(Spc700 *c, uint8_t v)
{
    rd(c, c->r.pc);
    push(c, v);
    idle(c);
}

/* SLEEP and STOP's loop, a pair of cycles. */
static void halted(Spc700 *c)
{
    rd(c, c->r.pc);
    idle(c);
}

/* ---- Instructions ------------------------------------------------------------------ */

/* The ALU operations of the columns x4h-x9h, a pair of rows each (opcode >> 5): OR, AND,
 * EOR, CMP, ADC, SBC; the stores' and the loads' rows (C0h-FFh) are their own. */
static const Alu ROW_ALU[6] = { op_or, op_and, op_eor, op_cmp, op_adc, op_sbc };

static const Shift ROW_SHIFT[4] = { op_asl, op_rol, op_lsr, op_ror };

CORE_INLINE bool condition(const Spc700 *c, unsigned opcode)
{
    static const uint8_t FLAGS[4] = {
        SPC700_FLAG_N, SPC700_FLAG_V, SPC700_FLAG_C, SPC700_FLAG_Z
    };
    return flag(c, FLAGS[opcode >> 6]) == ((opcode & 0x20u) != 0);
}

/* The columns x4h-x9h of opcodes 00h-BFh: an ALU's modes. */
static void alu_row(Spc700 *c, unsigned opcode, Alu op)
{
    switch (opcode & 0x1Fu) {
    case 0x04: direct_read(c, op, &c->r.a); break;
    case 0x05: absolute_read(c, op, &c->r.a); break;
    case 0x06: indirect_x_read(c, op); break;
    case 0x07: indexed_indirect_read(c, op); break;
    case 0x08: immediate_read(c, op, &c->r.a); break;
    case 0x09: direct_direct_modify(c, op, op == op_cmp); break;
    case 0x14: direct_indexed_read(c, op, &c->r.a, c->r.x); break;
    case 0x15: absolute_indexed_read(c, op, c->r.x); break;
    case 0x16: absolute_indexed_read(c, op, c->r.y); break;
    case 0x17: indirect_indexed_read(c, op); break;
    case 0x18: direct_immediate_modify(c, op, op == op_cmp); break;
    default:   indirect_x_indirect_y(c, op, op == op_cmp); break;   /* x19h */
    }
}

static void execute(Spc700 *c, unsigned opcode)
{
    unsigned low = opcode & 15u;
    Spc700Regs *r = &c->r;
    if (low == 1u) {
        call_table(c, opcode >> 4);
        return;
    }
    if (low == 2u) {
        absolute_bit_set(c, opcode >> 5, (opcode & 0x10u) == 0);
        return;
    }
    if (low == 3u) {
        branch_direct(c, opcode >> 5, (opcode & 0x10u) == 0, false);
        return;
    }
    if (low == 0x0Au && !(opcode & 0x10u)) {
        absolute_bit_modify(c, opcode >> 5);
        return;
    }
    if (low >= 4u && low <= 9u && opcode < 0xC0u) {
        alu_row(c, opcode, ROW_ALU[opcode >> 5]);
        return;
    }
    if ((low == 0x0Bu || low == 0x0Cu) && opcode < 0x80u) {
        Shift op = ROW_SHIFT[opcode >> 5];
        if (opcode & 0x10u) {
            if (low == 0x0Bu) {
                direct_indexed_modify(c, op);
            } else {
                implied_modify(c, op, &r->a);
            }
        } else if (low == 0x0Bu) {
            direct_modify(c, op);
        } else {
            absolute_modify(c, op);
        }
        return;
    }
    switch (opcode) {
    case 0x00: rd(c, r->pc); break;                                 /* NOP */
    case 0x0D: push_from(c, r->psw); break;
    case 0x0E: test_set_bits(c, true); break;
    case 0x0F: brk(c); break;
    case 0x10: case 0x30: case 0x50: case 0x70:
    case 0x90: case 0xB0: case 0xD0: case 0xF0:
        branch(c, condition(c, opcode));
        break;
    case 0x1A: direct_modify_word(c, -1); break;                    /* DECW */
    case 0x1D: implied_modify(c, op_dec, &r->x); break;
    case 0x1E: absolute_read(c, op_cmp, &r->x); break;
    case 0x1F: {                                                    /* JMP [!a+X] */
        uint16_t a = fetch16(c), pc;
        idle(c);
        pc = rd(c, (uint16_t)(a + r->x));
        r->pc = (uint16_t)(pc | rd(c, (uint16_t)(a + r->x + 1u)) << 8);
        break;
    }
    case 0x20: rd(c, r->pc); set(c, SPC700_FLAG_P, false); break;   /* CLRP */
    case 0x2D: push_from(c, r->a); break;
    case 0x2E: branch_direct(c, 0, false, true); break;             /* CBNE d */
    case 0x2F: branch(c, true); break;                              /* BRA */
    case 0x3A: direct_modify_word(c, 1); break;                     /* INCW */
    case 0x3D: implied_modify(c, op_inc, &r->x); break;
    case 0x3E: direct_read(c, op_cmp, &r->x); break;
    case 0x3F: {                                                    /* CALL */
        uint16_t a = fetch16(c);
        idle(c);
        call_to(c, a, 2);
        break;
    }
    case 0x40: rd(c, r->pc); set(c, SPC700_FLAG_P, true); break;    /* SETP */
    case 0x4D: push_from(c, r->x); break;
    case 0x4E: test_set_bits(c, false); break;
    case 0x4F: {                                                    /* PCALL */
        uint8_t a = fetch(c);
        idle(c);
        call_to(c, (uint16_t)(0xFF00u | a), 1);
        break;
    }
    case 0x5A: direct_read_word(c, op_cpw, false); break;           /* CMPW */
    case 0x5D: transfer(c, r->a, &r->x, true); break;
    case 0x5E: absolute_read(c, op_cmp, &r->y); break;
    case 0x5F: r->pc = fetch16(c); break;                           /* JMP !a */
    case 0x60: rd(c, r->pc); set(c, SPC700_FLAG_C, false); break;   /* CLRC */
    case 0x6D: push_from(c, r->y); break;
    case 0x6E: {                                                    /* DBNZ d */
        uint8_t a = fetch(c), v = (uint8_t)(load(c, a) - 1u), d;
        store(c, a, v);
        d = fetch(c);
        if (v != 0) {
            branch_to(c, d);
        }
        break;
    }
    case 0x6F: {                                                    /* RET */
        uint16_t pc;
        rd(c, r->pc);
        idle(c);
        pc = pull(c);
        r->pc = (uint16_t)(pc | pull(c) << 8);
        break;
    }
    case 0x7A: direct_read_word(c, op_adw, true); break;            /* ADDW */
    case 0x7D: transfer(c, r->x, &r->a, true); break;
    case 0x7E: direct_read(c, op_cmp, &r->y); break;
    case 0x7F: {                                                    /* RETI */
        uint16_t pc;
        rd(c, r->pc);
        idle(c);
        r->psw = pull(c);
        pc = pull(c);
        r->pc = (uint16_t)(pc | pull(c) << 8);
        break;
    }
    case 0x80: rd(c, r->pc); set(c, SPC700_FLAG_C, true); break;    /* SETC */
    case 0x8B: direct_modify(c, op_dec); break;
    case 0x8C: absolute_modify(c, op_dec); break;
    case 0x8D: immediate_read(c, op_ld, &r->y); break;
    case 0x8E: pull_to(c, &r->psw); break;                          /* POP PSW */
    case 0x8F: {                                                    /* MOV d, #i */
        uint8_t immediate = fetch(c), a = fetch(c);
        load(c, a);
        store(c, a, immediate);
        break;
    }
    case 0x9A: direct_read_word(c, op_sbw, true); break;            /* SUBW */
    case 0x9B: direct_indexed_modify(c, op_dec); break;
    case 0x9C: implied_modify(c, op_dec, &r->a); break;
    case 0x9D: transfer(c, r->sp, &r->x, true); break;
    case 0x9E: divide(c); break;
    case 0x9F: {                                                    /* XCN */
        rd(c, r->pc);
        idle(c);
        idle(c);
        idle(c);
        r->a = nz(c, (uint8_t)(r->a >> 4 | r->a << 4));
        break;
    }
    case 0xA0: rd(c, r->pc); idle(c); set(c, SPC700_FLAG_I, true); break;   /* EI */
    case 0xAB: direct_modify(c, op_inc); break;
    case 0xAC: absolute_modify(c, op_inc); break;
    case 0xAD: immediate_read(c, op_cmp, &r->y); break;
    case 0xAE: pull_to(c, &r->a); break;
    case 0xAF:                                                      /* MOV (X)+, A */
        rd(c, r->pc);
        idle(c);
        store(c, r->x++, r->a);
        break;
    case 0xBA: direct_read_word(c, op_ldw, true); break;            /* MOVW YA, d */
    case 0xBB: direct_indexed_modify(c, op_inc); break;
    case 0xBC: implied_modify(c, op_inc, &r->a); break;
    case 0xBD: transfer(c, r->x, &r->sp, false); break;
    case 0xBE: decimal_adjust(c, false); break;
    case 0xBF:                                                      /* MOV A, (X)+ */
        rd(c, r->pc);
        r->a = load(c, r->x++);
        idle(c);
        nz(c, r->a);
        break;
    case 0xC0: rd(c, r->pc); idle(c); set(c, SPC700_FLAG_I, false); break;  /* DI */
    case 0xC4: direct_write(c, r->a); break;
    case 0xC5: absolute_write(c, r->a); break;
    case 0xC6: indirect_x_write(c, r->a); break;
    case 0xC7: indexed_indirect_write(c, r->a); break;
    case 0xC8: immediate_read(c, op_cmp, &r->x); break;
    case 0xC9: absolute_write(c, r->x); break;
    case 0xCB: direct_write(c, r->y); break;
    case 0xCC: absolute_write(c, r->y); break;
    case 0xCD: immediate_read(c, op_ld, &r->x); break;
    case 0xCE: pull_to(c, &r->x); break;
    case 0xCF: multiply(c); break;
    case 0xD4: direct_indexed_write(c, r->a, r->x); break;
    case 0xD5: absolute_indexed_write(c, r->x); break;
    case 0xD6: absolute_indexed_write(c, r->y); break;
    case 0xD7: indirect_indexed_write(c, r->a); break;
    case 0xD8: direct_write(c, r->x); break;
    case 0xD9: direct_indexed_write(c, r->x, r->y); break;
    case 0xDA: {                                                    /* MOVW d, YA */
        uint8_t a = fetch(c);
        load(c, a);
        store(c, a, r->a);
        store(c, (uint8_t)(a + 1u), r->y);
        break;
    }
    case 0xDB: direct_indexed_write(c, r->y, r->x); break;
    case 0xDC: implied_modify(c, op_dec, &r->y); break;
    case 0xDD: transfer(c, r->y, &r->a, true); break;
    case 0xDE: {                                                    /* CBNE d+X */
        uint8_t a = fetch(c), v, d;
        idle(c);
        v = load(c, (uint8_t)(a + r->x));
        idle(c);
        d = fetch(c);
        if (r->a != v) {
            branch_to(c, d);
        }
        break;
    }
    case 0xDF: decimal_adjust(c, true); break;
    case 0xE0:                                                      /* CLRV */
        rd(c, r->pc);
        r->psw = (uint8_t)(r->psw & ~(SPC700_FLAG_H | SPC700_FLAG_V));
        break;
    case 0xE4: direct_read(c, op_ld, &r->a); break;
    case 0xE5: absolute_read(c, op_ld, &r->a); break;
    case 0xE6: indirect_x_read(c, op_ld); break;
    case 0xE7: indexed_indirect_read(c, op_ld); break;
    case 0xE8: immediate_read(c, op_ld, &r->a); break;
    case 0xE9: absolute_read(c, op_ld, &r->x); break;
    case 0xEB: direct_read(c, op_ld, &r->y); break;
    case 0xEC: absolute_read(c, op_ld, &r->y); break;
    case 0xED:                                                      /* NOTC */
        rd(c, r->pc);
        idle(c);
        r->psw ^= SPC700_FLAG_C;
        break;
    case 0xEE: pull_to(c, &r->y); break;
    case 0xEF: c->sleeping = true; halted(c); break;                /* SLEEP */
    case 0xF4: direct_indexed_read(c, op_ld, &r->a, r->x); break;
    case 0xF5: absolute_indexed_read(c, op_ld, r->x); break;
    case 0xF6: absolute_indexed_read(c, op_ld, r->y); break;
    case 0xF7: indirect_indexed_read(c, op_ld); break;
    case 0xF8: direct_read(c, op_ld, &r->x); break;
    case 0xF9: direct_indexed_read(c, op_ld, &r->x, r->y); break;
    case 0xFA: {                                                    /* MOV dd, ds */
        uint8_t source = fetch(c), v = load(c, source);
        store(c, fetch(c), v);
        break;
    }
    case 0xFB: direct_indexed_read(c, op_ld, &r->y, r->x); break;
    case 0xFC: implied_modify(c, op_inc, &r->y); break;
    case 0xFD: transfer(c, r->a, &r->y, true); break;
    case 0xFE: {                                                    /* DBNZ Y */
        uint8_t d;
        rd(c, r->pc);
        idle(c);
        d = fetch(c);
        if (--r->y != 0) {
            branch_to(c, d);
        }
        break;
    }
    default: c->stopped = true; halted(c); break;                   /* FFh: STOP */
    }
}

/* ---- API ------------------------------------------------------------------------- */

void spc700_init(Spc700 *c, const Spc700Bus *bus, uint8_t *ram)
{
    memset(c, 0, sizeof *c);
    c->bus = *bus;
    c->ram = ram;
    c->ram_cycle = 1;
    c->idle_cycle = 1;
    c->r.sp = 0xEF;
    c->r.psw = SPC700_FLAG_Z;
}

void spc700_reset(Spc700 *c)
{
    uint32_t t = c->t;
    uint16_t pc = rd(c, 0xFFFEu);
    c->r.pc = (uint16_t)(pc | rd(c, 0xFFFFu) << 8);
    c->t = t;
    c->sleeping = false;
    c->stopped = false;
}

void spc700_run(Spc700 *c, uint32_t limit)
{
    c->limit = limit;
    while (c->t < c->limit) {
        if (c->sleeping || c->stopped) {
            halted(c);
        } else {
            execute(c, fetch(c));
        }
    }
}
