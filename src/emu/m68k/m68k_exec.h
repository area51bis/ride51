/*
 * emu/m68k/m68k_exec.h - The 68000's instructions (included once, by
 * m68k.c, after its bus and exception functions).
 *
 * Each handler makes its instruction's bus cycles in the chip's order:
 * `ext` for an extension word, `prefetch` for the instruction's own
 * prefetch, `idle` for internal cycles. The effective address's mode
 * comes decoded as an index (M_*), its register from the opcode.
 */

/* ---- Sizes, flags, conditions ----------------------------------------------------- */

enum { SZ_B, SZ_W, SZ_L };

static const uint32_t SIZE_MASK[3] = { 0xFFu, 0xFFFFu, 0xFFFFFFFFu };
static const uint32_t SIZE_MSB[3] = { 0x80u, 0x8000u, 0x80000000u };

/* The effective-address modes, in the order of the opcode's mode field
 * and, for mode 7, its register field. */
enum {
    M_DN, M_AN, M_AI, M_PI, M_PD, M_DI, M_IX, M_AW, M_AL, M_PCDI, M_PCIX, M_IMM, M_BAD
};

#define EA_DN   (1u << M_DN)
#define EA_AN   (1u << M_AN)
#define EA_PI   (1u << M_PI)
#define EA_PD   (1u << M_PD)
#define EA_IMM  (1u << M_IMM)
#define EA_ALL       0x0FFFu
#define EA_DATA      (EA_ALL & ~EA_AN)
#define EA_MEM       (EA_DATA & ~EA_DN)
#define EA_CONTROL   0x07E4u   /* (An), (d16,An), (d8,An,Xn), abs, PC-relative */
#define EA_ALTERABLE 0x01FFu
#define EA_DATA_ALT  (EA_ALTERABLE & ~EA_AN)
#define EA_MEM_ALT   (EA_DATA_ALT & ~EA_DN)
#define EA_CTRL_ALT  (EA_CONTROL & EA_ALTERABLE)

CORE_FORCE_INLINE unsigned ea_mode(unsigned field)
{
    unsigned mode = (field >> 3) & 7u;
    if (mode < 7u) {
        return mode;
    }
    return (field & 7u) <= 4u ? 7u + (field & 7u) : M_BAD;
}

CORE_FORCE_INLINE uint32_t sext8(uint32_t v)
{
    return (uint32_t)(int32_t)(int8_t)(uint8_t)v;
}

CORE_FORCE_INLINE uint32_t sext16(uint32_t v)
{
    return (uint32_t)(int32_t)(int16_t)(uint16_t)v;
}

/* Dn's low byte, word or all of it written. */
CORE_FORCE_INLINE void set_d(M68k *c, unsigned r, unsigned sz, uint32_t v)
{
    uint32_t m = SIZE_MASK[sz];
    D(r) = (D(r) & ~m) | (v & m);
}

CORE_FORCE_INLINE void set_ccr(M68k *c, unsigned flags)
{
    SR = (uint16_t)((SR & 0xFF00u) | (flags & 0x1Fu));
}

/* N and Z from `v`, V and C clear, X kept: a move's or a logic's. */
CORE_FORCE_INLINE void logic_flags(M68k *c, unsigned sz, uint32_t v)
{
    unsigned f = SR & (FX | 0xFF00u);
    if (v & SIZE_MSB[sz]) {
        f |= FN;
    }
    if ((v & SIZE_MASK[sz]) == 0) {
        f |= FZ;
    }
    SR = (uint16_t)f;
}

/* d + s + x; ADDX (`extend`) keeps Z when the result is 0. */
static uint32_t add(M68k *c, unsigned sz, uint32_t s, uint32_t d, uint32_t x, bool extend)
{
    uint32_t m = SIZE_MASK[sz], msb = SIZE_MSB[sz];
    uint32_t r = (d + s + x) & m;
    unsigned f = SR & (extend ? (FZ | 0xFF00u) : 0xFF00u);
    if (((s & d) | (~r & (s | d))) & msb) {
        f |= FC | FX;
    }
    if (~(s ^ d) & (s ^ r) & msb) {
        f |= FV;
    }
    if (r & msb) {
        f |= FN;
    }
    if (r != 0) {
        f &= ~FZ;
    } else if (!extend) {
        f |= FZ;
    }
    SR = (uint16_t)f;
    return r;
}

/* d - s - x; SUBX (`extend`) keeps Z when the result is 0; CMP (`!set_x`)
 * keeps X. */
static uint32_t sub(M68k *c, unsigned sz, uint32_t s, uint32_t d, uint32_t x, bool extend,
                    bool set_x)
{
    uint32_t m = SIZE_MASK[sz], msb = SIZE_MSB[sz];
    uint32_t r = (d - s - x) & m;
    unsigned keep = 0xFF00u | (extend ? FZ : 0u) | (set_x ? 0u : FX);
    unsigned f = SR & keep;
    if (((s & ~d) | (r & ~d) | (s & r)) & msb) {
        f |= set_x ? (FC | FX) : FC;
    }
    if ((s ^ d) & (r ^ d) & msb) {
        f |= FV;
    }
    if (r & msb) {
        f |= FN;
    }
    if (r != 0) {
        f &= ~FZ;
    } else if (!extend) {
        f |= FZ;
    }
    SR = (uint16_t)f;
    return r;
}

static bool cond(const M68k *c, unsigned cc)
{
    bool fc = (SR & FC) != 0, fv = (SR & FV) != 0, fz = (SR & FZ) != 0, fn = (SR & FN) != 0;
    switch (cc & 15u) {
    case 0:  return true;                    /* T */
    case 1:  return false;                   /* F */
    case 2:  return !fc && !fz;              /* HI */
    case 3:  return fc || fz;                /* LS */
    case 4:  return !fc;                     /* CC */
    case 5:  return fc;                      /* CS */
    case 6:  return !fz;                     /* NE */
    case 7:  return fz;                      /* EQ */
    case 8:  return !fv;                     /* VC */
    case 9:  return fv;                      /* VS */
    case 10: return !fn;                     /* PL */
    case 11: return fn;                      /* MI */
    case 12: return fn == fv;                /* GE */
    case 13: return fn != fv;                /* LT */
    case 14: return !fz && fn == fv;         /* GT */
    default: return fz || fn != fv;          /* LE */
    }
}

/* ---- Effective addresses ---------------------------------------------------------- */

/* (An)+ and -(An)'s step: a byte's on A7 is 2, to keep it even. */
CORE_FORCE_INLINE uint32_t step(unsigned sz, unsigned r)
{
    return (sz == SZ_B && r == 7u) ? 2u : 1u << sz;
}

/* The brief extension word's index plus its displacement, from `base`. */
static uint32_t indexed(M68k *c, uint32_t base)
{
    uint16_t e = ext(c);
    unsigned xr = (e >> 12) & 7u;
    uint32_t x = (e & 0x8000u) ? A(xr) : D(xr);
    if (!(e & 0x0800u)) {
        x = sext16(x);
    }
    return base + x + sext8(e);
}

/* A memory operand's address, its extension words and internal cycles
 * taken as an operand's are. */
static uint32_t ea_address(M68k *c, unsigned m, unsigned r, unsigned sz)
{
    uint32_t a;
    switch (m) {
    case M_AI:
        return A(r);
    case M_PI:
        a = A(r);
        A(r) += step(sz, r);
        return a;
    case M_PD:
        idle(c, 2);
        A(r) -= step(sz, r);
        return A(r);
    case M_DI:
        a = A(r);
        return a + sext16(ext(c));
    case M_IX:
        idle(c, 2);
        return indexed(c, A(r));
    case M_AW:
        return sext16(ext(c));
    case M_AL:
        a = (uint32_t)ext(c) << 16;
        return a | ext(c);
    case M_PCDI:
        a = PC + 2u;
        return a + sext16(ext(c));
    default:   /* M_PCIX */
        idle(c, 2);
        return indexed(c, PC + 2u);
    }
}

/* An operand in memory (PC-relative ones too: the chip posts data
 * space's function code for them). */
static uint32_t read_at(M68k *c, uint32_t a, unsigned sz)
{
    uint32_t v;
    if (sz == SZ_B) {
        return rd8(c, a);
    }
    v = rd16(c, a);
    return sz == SZ_W ? v : (v << 16) | rd16(c, a + 2u);
}

/* A long written high word first. */
static void write_at(M68k *c, uint32_t a, unsigned sz, uint32_t v)
{
    if (sz == SZ_B) {
        wr8(c, a, (uint8_t)v);
    } else if (sz == SZ_W) {
        wr16(c, a, (uint16_t)v);
    } else {
        wr16(c, a, (uint16_t)(v >> 16));
        wr16(c, a + 2u, (uint16_t)v);
    }
}

/* A long written low word first (read-modify-write, -(An)). */
static void write_low_first(M68k *c, uint32_t a, unsigned sz, uint32_t v)
{
    if (sz != SZ_L) {
        write_at(c, a, sz, v);
        return;
    }
    wr16(c, a + 2u, (uint16_t)v);
    wr16(c, a, (uint16_t)(v >> 16));
}

static uint32_t read_imm(M68k *c, unsigned sz)
{
    uint32_t v = ext(c);
    if (sz == SZ_L) {
        return (v << 16) | ext(c);
    }
    return sz == SZ_B ? v & 0xFFu : v;
}

/* A source operand of any mode. */
static uint32_t read_ea(M68k *c, unsigned m, unsigned r, unsigned sz)
{
    switch (m) {
    case M_DN:
        return D(r) & SIZE_MASK[sz];
    case M_AN:
        return A(r) & SIZE_MASK[sz];
    case M_IMM:
        return read_imm(c, sz);
    default:
        return read_at(c, ea_address(c, m, r, sz), sz);
    }
}

CORE_FORCE_INLINE bool is_register(unsigned m)
{
    return m <= M_AN;
}

/* ---- Exceptions an instruction raises ------------------------------------------- */

static void op_illegal(M68k *c, unsigned op)
{
    CORE_UNUSED(op);
    idle(c, 4);
    exception(c, M68K_VECTOR_ILLEGAL, PC);
}

static void op_line_a(M68k *c, unsigned op)
{
    CORE_UNUSED(op);
    idle(c, 4);
    exception(c, M68K_VECTOR_LINE_A, PC);
}

static void op_line_f(M68k *c, unsigned op)
{
    CORE_UNUSED(op);
    idle(c, 4);
    exception(c, M68K_VECTOR_LINE_F, PC);
}

/* A privileged instruction in user mode: true if it was. */
CORE_FORCE_INLINE bool privilege_violated(M68k *c)
{
    if (CORE_LIKELY(SR & FS)) {
        return false;
    }
    idle(c, 4);
    exception(c, M68K_VECTOR_PRIVILEGE, PC);
    return true;
}

/* ---- Moves --------------------------------------------------------------------------- */

static const unsigned MOVE_SIZE[4] = { SZ_B, SZ_B, SZ_L, SZ_W };   /* by the opcode's bits 13-12 */

static void op_move(M68k *c, unsigned op)
{
    unsigned sz = MOVE_SIZE[(op >> 12) & 3u];
    unsigned dr = (op >> 9) & 7u, dm = ea_mode(((op >> 3) & 0x38u) | dr);
    unsigned sm = ea_mode(op & 0x3Fu);
    uint32_t v = read_ea(c, sm, op & 7u, sz);
    uint32_t a;
    logic_flags(c, sz, v);
    switch (dm) {
    case M_DN:
        set_d(c, dr, sz, v);
        prefetch(c);
        return;
    case M_AI:
        write_at(c, A(dr), sz, v);
        break;
    case M_PI:   /* the register stepped once written: an address error leaves it */
        write_at(c, A(dr), sz, v);
        A(dr) += step(sz, dr);
        break;
    case M_PD:   /* stepped a word at a time, each before its write; a long's low word first */
        prefetch(c);
        if (sz == SZ_L) {
            A(dr) -= 2;
            wr16(c, A(dr), (uint16_t)v);
            A(dr) -= 2;
            wr16(c, A(dr), (uint16_t)(v >> 16));
            return;
        }
        A(dr) -= step(sz, dr);
        write_at(c, A(dr), sz, v);
        return;
    case M_IX:
        idle(c, 2);
        a = indexed(c, A(dr));
        write_at(c, a, sz, v);
        break;
    case M_AL:
        a = (uint32_t)ext(c) << 16;
        if (is_register(sm) || sm == M_IMM) {
            a |= ext(c);
            write_at(c, a, sz, v);
            break;
        }
        a |= c->r.irc;   /* from memory: written, then both prefetch words fetched */
        write_at(c, a, sz, v);
        PC += 2;
        c->r.irc = fetch(c, PC + 2u);
        break;
    default:   /* (d16,An), (xxx).W */
        a = ea_address(c, dm, dr, sz);
        write_at(c, a, sz, v);
        break;
    }
    prefetch(c);
}

static void op_movea(M68k *c, unsigned op)
{
    unsigned sz = (op & 0x1000u) ? SZ_W : SZ_L;
    uint32_t v = read_ea(c, ea_mode(op & 0x3Fu), op & 7u, sz);
    A((op >> 9) & 7u) = sz == SZ_W ? sext16(v) : v;
    prefetch(c);
}

static void op_moveq(M68k *c, unsigned op)
{
    uint32_t v = sext8(op);
    D((op >> 9) & 7u) = v;
    logic_flags(c, SZ_L, v);
    prefetch(c);
}

static void op_move_from_sr(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu);
    uint32_t a;
    if (m == M_DN) {
        set_d(c, op & 7u, SZ_W, SR);
        prefetch(c);
        idle(c, 2);
        return;
    }
    a = ea_address(c, m, op & 7u, SZ_W);
    rd16(c, a);
    prefetch(c);
    wr16(c, a, SR);
}

/* SR or CCR written: `cycles` internal cycles, then the prefetch refilled. */
static void refill(M68k *c, unsigned cycles)
{
    idle(c, cycles);
    c->r.irc = fetch(c, PC + 2u);
    prefetch(c);
}

static void op_move_to_ccr(M68k *c, unsigned op)
{
    uint32_t v = read_ea(c, ea_mode(op & 0x3Fu), op & 7u, SZ_W);
    set_ccr(c, v);
    refill(c, 4);
}

static void op_move_to_sr(M68k *c, unsigned op)
{
    uint32_t v;
    if (privilege_violated(c)) {
        return;
    }
    v = read_ea(c, ea_mode(op & 0x3Fu), op & 7u, SZ_W);
    set_sr(c, v);
    refill(c, 4);
}

static void op_move_usp(M68k *c, unsigned op)
{
    if (privilege_violated(c)) {
        return;
    }
    if (op & 8u) {
        A(op & 7u) = c->r.usp;
    } else {
        c->r.usp = A(op & 7u);
    }
    prefetch(c);
}

static void op_exg(M68k *c, unsigned op)
{
    unsigned x = (op >> 9) & 7u, y = op & 7u;
    uint32_t t;
    switch (op & 0xF8u) {
    case 0x40u:
        t = D(x); D(x) = D(y); D(y) = t;
        break;
    case 0x48u:
        t = A(x); A(x) = A(y); A(y) = t;
        break;
    default:   /* 0x88: Dx, Ay */
        t = D(x); D(x) = A(y); A(y) = t;
        break;
    }
    prefetch(c);
    idle(c, 2);
}

static void op_swap(M68k *c, unsigned op)
{
    uint32_t v = D(op & 7u);
    v = (v >> 16) | (v << 16);
    D(op & 7u) = v;
    logic_flags(c, SZ_L, v);
    prefetch(c);
}

static void op_ext(M68k *c, unsigned op)
{
    unsigned r = op & 7u;
    if (op & 0x40u) {
        D(r) = sext16(D(r));
        logic_flags(c, SZ_L, D(r));
    } else {
        set_d(c, r, SZ_W, sext8(D(r)));
        logic_flags(c, SZ_W, D(r));
    }
    prefetch(c);
}

/* MOVEM's registers by the mask's bit: D0-D7, A0-A7. */
CORE_FORCE_INLINE uint32_t *movem_reg(M68k *c, unsigned i)
{
    return i < 8u ? &D(i) : &A(i - 8u);
}

static void op_movem_to_mem(M68k *c, unsigned op)
{
    unsigned sz = (op & 0x40u) ? SZ_L : SZ_W;
    unsigned m = ea_mode(op & 0x3Fu), r = op & 7u, i;
    uint16_t mask = ext(c);
    uint32_t a;
    if (m == M_PD) {   /* the mask reversed: bit 0 is A7; each long low word first */
        a = A(r);
        for (i = 0; i < 16u; i++) {
            if (mask & (1u << i)) {
                uint32_t v = *movem_reg(c, 15u - i);
                if (sz == SZ_L) {
                    a -= 2;
                    wr16(c, a, (uint16_t)v);
                    a -= 2;
                    wr16(c, a, (uint16_t)(v >> 16));
                } else {
                    a -= 2;
                    wr16(c, a, (uint16_t)v);
                }
            }
        }
        A(r) = a;
    } else {
        a = ea_address(c, m, r, sz);
        for (i = 0; i < 16u; i++) {
            if (mask & (1u << i)) {
                write_at(c, a, sz, *movem_reg(c, i));
                a += 2u << (sz == SZ_L);
            }
        }
    }
    prefetch(c);
}

static void op_movem_from_mem(M68k *c, unsigned op)
{
    unsigned sz = (op & 0x40u) ? SZ_L : SZ_W;
    unsigned m = ea_mode(op & 0x3Fu), r = op & 7u, i;
    uint16_t mask = ext(c);
    uint32_t a = m == M_PI ? A(r) : ea_address(c, m, r, sz);
    if (m == M_PI) {
        A(r) = a + 2u;   /* as an address error finds it */
    }
    for (i = 0; i < 16u; i++) {
        if (mask & (1u << i)) {
            uint32_t v = read_at(c, a, sz);
            *movem_reg(c, i) = sz == SZ_W ? sext16(v) : v;
            a += 2u << (sz == SZ_L);
        }
    }
    read_at(c, a, SZ_W);   /* one word more */
    if (m == M_PI) {
        A(r) = a;
    }
    prefetch(c);
}

static void op_movep(M68k *c, unsigned op)
{
    unsigned dr = (op >> 9) & 7u, n = (op & 0x40u) ? 4u : 2u, i;
    uint32_t a = A(op & 7u) + sext16(ext(c));
    if (op & 0x80u) {   /* register to memory */
        uint32_t v = D(dr);
        for (i = 0; i < n; i++) {
            wr8(c, a + 2u * i, (uint8_t)(v >> (8u * (n - 1u - i))));
        }
    } else {
        uint32_t v = 0;
        for (i = 0; i < n; i++) {
            v = (v << 8) | rd8(c, a + 2u * i);
        }
        set_d(c, dr, n == 4u ? SZ_L : SZ_W, v);
    }
    prefetch(c);
}

static void op_lea(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu);
    uint32_t a = ea_address(c, m, op & 7u, SZ_L);
    if (m == M_IX || m == M_PCIX) {
        idle(c, 2);
    }
    A((op >> 9) & 7u) = a;
    prefetch(c);
}

/* A long pushed, its high word written first. */
static void push32(M68k *c, uint32_t v)
{
    A(7) -= 4;
    wr16(c, A(7), (uint16_t)(v >> 16));
    wr16(c, A(7) + 2u, (uint16_t)v);
}

static void op_pea(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu);
    uint32_t a = ea_address(c, m, op & 7u, SZ_L);
    if (m == M_IX || m == M_PCIX) {
        idle(c, 2);
    }
    if (m == M_AW || m == M_AL) {   /* pushed before the prefetch */
        push32(c, a);
        prefetch(c);
        return;
    }
    prefetch(c);
    push32(c, a);
}

/* ---- Arithmetic and logic ------------------------------------------------------------ */

enum { K_OR, K_AND, K_SUB, K_ADD, K_CMP, K_EOR };

/* The operation by the opcode's first nibble. */
static const uint8_t ALU_KIND[16] = {
    0, 0, 0, 0, 0, 0, 0, 0, K_OR, K_SUB, 0, K_CMP, K_AND, K_ADD, 0, 0
};

static uint32_t alu(M68k *c, unsigned kind, unsigned sz, uint32_t s, uint32_t d)
{
    switch (kind) {
    case K_OR:
        d |= s;
        break;
    case K_AND:
        d &= s;
        break;
    case K_EOR:
        d ^= s;
        break;
    case K_ADD:
        return add(c, sz, s, d, 0, false);
    case K_SUB:
        return sub(c, sz, s, d, 0, false, true);
    default:   /* K_CMP */
        sub(c, sz, s, d, 0, false, false);
        return d;
    }
    logic_flags(c, sz, d);
    return d;
}

/* OR, SUB, CMP, AND, ADD <ea>,Dn. */
static void op_alu_to_reg(M68k *c, unsigned op)
{
    unsigned kind = ALU_KIND[op >> 12], sz = (op >> 6) & 3u, m = ea_mode(op & 0x3Fu);
    unsigned dr = (op >> 9) & 7u;
    uint32_t s = read_ea(c, m, op & 7u, sz);
    uint32_t r = alu(c, kind, sz, s, D(dr) & SIZE_MASK[sz]);
    prefetch(c);
    if (kind != K_CMP) {
        set_d(c, dr, sz, r);
    }
    if (sz == SZ_L) {
        idle(c, (kind == K_CMP || !(is_register(m) || m == M_IMM)) ? 2u : 4u);
    }
}

/* OR, SUB, EOR, AND, ADD Dn,<ea>: memory read, modified and written. */
static void op_alu_to_mem(M68k *c, unsigned op)
{
    unsigned kind = (op >> 12) == 0xBu ? K_EOR : ALU_KIND[op >> 12];
    unsigned sz = (op >> 6) & 3u, m = ea_mode(op & 0x3Fu), r = op & 7u;
    uint32_t s = D((op >> 9) & 7u) & SIZE_MASK[sz], a, d;
    if (m == M_DN) {   /* EOR Dn,Dn */
        set_d(c, r, sz, alu(c, kind, sz, s, D(r) & SIZE_MASK[sz]));
        prefetch(c);
        if (sz == SZ_L) {
            idle(c, 4);
        }
        return;
    }
    a = ea_address(c, m, r, sz);
    d = read_at(c, a, sz);
    d = alu(c, kind, sz, s, d);
    prefetch(c);
    write_low_first(c, a, sz, d);
}

/* ADDA, SUBA, CMPA. */
static void op_alu_address(M68k *c, unsigned op)
{
    unsigned kind = ALU_KIND[op >> 12], sz = (op & 0x100u) ? SZ_L : SZ_W;
    unsigned m = ea_mode(op & 0x3Fu), ar = (op >> 9) & 7u;
    uint32_t s = read_ea(c, m, op & 7u, sz);
    if (sz == SZ_W) {
        s = sext16(s);
    }
    prefetch(c);
    switch (kind) {
    case K_ADD:
        A(ar) += s;
        break;
    case K_SUB:
        A(ar) -= s;
        break;
    default:   /* K_CMP */
        sub(c, SZ_L, s, A(ar), 0, false, false);
        idle(c, 2);
        return;
    }
    idle(c, (sz == SZ_W || is_register(m) || m == M_IMM) ? 4u : 2u);
}

/* ORI, ANDI, SUBI, ADDI, EORI, CMPI by bits 11-9. */
static const uint8_t IMM_KIND[8] = { K_OR, K_AND, K_SUB, K_ADD, 0, K_EOR, K_CMP, 0 };

static void op_alu_imm(M68k *c, unsigned op)
{
    unsigned kind = IMM_KIND[(op >> 9) & 7u], sz = (op >> 6) & 3u;
    unsigned m = ea_mode(op & 0x3Fu), r = op & 7u;
    uint32_t s = read_imm(c, sz), a, d;
    if (m == M_DN) {
        d = alu(c, kind, sz, s, D(r) & SIZE_MASK[sz]);
        prefetch(c);
        if (kind != K_CMP) {
            set_d(c, r, sz, d);
        }
        if (sz == SZ_L) {
            idle(c, kind == K_CMP ? 2u : 4u);
        }
        return;
    }
    a = ea_address(c, m, r, sz);
    d = read_at(c, a, sz);
    d = alu(c, kind, sz, s, d);
    prefetch(c);
    if (kind != K_CMP) {
        write_low_first(c, a, sz, d);
    }
}

/* ORI, ANDI, EORI to CCR and SR. */
static void op_imm_sr(M68k *c, unsigned op)
{
    unsigned v, kind = IMM_KIND[(op >> 9) & 7u];
    if ((op & 0x40u) && privilege_violated(c)) {
        return;
    }
    v = ext(c);
    if (!(op & 0x40u)) {
        v = (v & 0xFFu) | 0xFF00u * (kind == K_AND);
    }
    switch (kind) {
    case K_OR:
        v = SR | v;
        break;
    case K_AND:
        v = SR & v;
        break;
    default:   /* K_EOR */
        v = SR ^ v;
        break;
    }
    if (op & 0x40u) {
        set_sr(c, v);
    } else {
        set_ccr(c, v);
    }
    refill(c, 8);
}

/* ADDQ, SUBQ. */
static void op_addq(M68k *c, unsigned op)
{
    unsigned sz = (op >> 6) & 3u, m = ea_mode(op & 0x3Fu), r = op & 7u;
    uint32_t s = ((op >> 9) - 1u) % 8u + 1u, a, d;
    bool minus = (op & 0x100u) != 0;
    if (m == M_AN) {   /* the whole register; a word's takes longer */
        A(r) = minus ? A(r) - s : A(r) + s;
        prefetch(c);
        idle(c, sz == SZ_W ? 4u : 2u);
        return;
    }
    if (m == M_DN) {
        d = D(r) & SIZE_MASK[sz];
        d = minus ? sub(c, sz, s, d, 0, false, true) : add(c, sz, s, d, 0, false);
        set_d(c, r, sz, d);
        prefetch(c);
        if (sz == SZ_L) {
            idle(c, 4);
        }
        return;
    }
    a = ea_address(c, m, r, sz);
    d = read_at(c, a, sz);
    d = minus ? sub(c, sz, s, d, 0, false, true) : add(c, sz, s, d, 0, false);
    prefetch(c);
    write_low_first(c, a, sz, d);
}

/* ADDX, SUBX; ABCD, SBCD: Dy,Dx or -(Ay),-(Ax). */
static uint32_t extend_op(M68k *c, unsigned op, unsigned sz, uint32_t s, uint32_t d);

static void op_extend(M68k *c, unsigned op)
{
    bool bcd = ((op >> 12) & 0xBu) == 0x8u;   /* 1000 (SBCD) or 1100 (ABCD) */
    unsigned sz = bcd ? SZ_B : (op >> 6) & 3u, x = (op >> 9) & 7u, y = op & 7u;
    uint32_t s, d, ax, ay;
    if (!(op & 8u)) {
        d = extend_op(c, op, sz, D(y) & SIZE_MASK[sz], D(x) & SIZE_MASK[sz]);
        set_d(c, x, sz, d);
        prefetch(c);
        if (sz == SZ_L) {
            idle(c, 4);
        } else if (bcd) {
            idle(c, 2);
        }
        return;
    }
    idle(c, 2);
    if (sz == SZ_L) {
        A(y) -= 2;
        s = rd16(c, A(y));
        A(y) -= 2;
        s |= (uint32_t)rd16(c, A(y)) << 16;
        A(x) -= 2;
        d = rd16(c, A(x));
        A(x) -= 2;
        d |= (uint32_t)rd16(c, A(x)) << 16;
        d = extend_op(c, op, sz, s, d);
        wr16(c, A(x) + 2u, (uint16_t)d);
        prefetch(c);
        wr16(c, A(x), (uint16_t)(d >> 16));
        return;
    }
    A(y) -= step(sz, y);
    ay = A(y);
    s = read_at(c, ay, sz);
    A(x) -= step(sz, x);
    ax = A(x);
    d = read_at(c, ax, sz);
    d = extend_op(c, op, sz, s, d);
    prefetch(c);
    write_at(c, ax, sz, d);
}

/* ABCD: binary sum corrected by digit, as the chip does (V and N too). */
static uint32_t abcd(M68k *c, uint32_t s, uint32_t d)
{
    unsigned x = (SR & FX) ? 1u : 0u;
    unsigned ss = (s + d + x) & 0x1FFu;
    unsigned bc = ((s & d) | (~ss & (s | d))) & 0x88u;
    unsigned dc = (((ss + 0x66u) ^ ss) & 0x110u) >> 1;
    unsigned corf = (bc | dc) - ((bc | dc) >> 2);
    unsigned res = (ss + corf) & 0xFFu;
    unsigned f = SR & (FZ | 0xFF00u);
    if ((bc | (ss & ~res)) & 0x80u) {
        f |= FX | FC;
    }
    if (~ss & res & 0x80u) {
        f |= FV;
    }
    if (res & 0x80u) {
        f |= FN;
    }
    if (res != 0) {
        f &= ~FZ;
    }
    SR = (uint16_t)f;
    return res;
}

static uint32_t sbcd(M68k *c, uint32_t s, uint32_t d)
{
    unsigned x = (SR & FX) ? 1u : 0u;
    unsigned dd = (d - s - x) & 0xFFu;
    unsigned bc = ((~d & s) | (dd & ~d) | (dd & s)) & 0x88u;
    unsigned corf = bc - (bc >> 2);
    unsigned res = (dd - corf) & 0xFFu;
    unsigned f = SR & (FZ | 0xFF00u);
    if ((bc | (~dd & res)) & 0x80u) {
        f |= FX | FC;
    }
    if (dd & ~res & 0x80u) {
        f |= FV;
    }
    if (res & 0x80u) {
        f |= FN;
    }
    if (res != 0) {
        f &= ~FZ;
    }
    SR = (uint16_t)f;
    return res;
}

static uint32_t extend_op(M68k *c, unsigned op, unsigned sz, uint32_t s, uint32_t d)
{
    uint32_t x = (SR & FX) ? 1u : 0u;
    switch (op >> 12) {
    case 0x8u:
        return sbcd(c, s, d);
    case 0x9u:
        return sub(c, sz, s, d, x, true, true);
    case 0xCu:
        return abcd(c, s, d);
    default:   /* 0xD */
        return add(c, sz, s, d, x, true);
    }
}

static void op_nbcd(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu), r = op & 7u;
    uint32_t a, v;
    if (m == M_DN) {
        set_d(c, r, SZ_B, sbcd(c, D(r) & 0xFFu, 0));
        prefetch(c);
        idle(c, 2);
        return;
    }
    a = ea_address(c, m, r, SZ_B);
    v = sbcd(c, rd8(c, a), 0);
    prefetch(c);
    wr8(c, a, (uint8_t)v);
}

static void op_cmpm(M68k *c, unsigned op)
{
    unsigned sz = (op >> 6) & 3u, x = (op >> 9) & 7u, y = op & 7u;
    uint32_t s, d;
    A(y) += step(sz, y);
    s = read_at(c, A(y) - step(sz, y), sz);
    A(x) += step(sz, x);
    d = read_at(c, A(x) - step(sz, x), sz);
    sub(c, sz, s, d, 0, false, false);
    prefetch(c);
}

/* NEGX, CLR, NEG, NOT by bits 11-9. */
static uint32_t unary(M68k *c, unsigned op, unsigned sz, uint32_t v)
{
    switch ((op >> 9) & 7u) {
    case 0:
        return sub(c, sz, v, 0, (SR & FX) ? 1u : 0u, true, true);
    case 1:
        logic_flags(c, sz, 0);
        return 0;
    case 2:
        return sub(c, sz, v, 0, 0, false, true);
    default:   /* 3 */
        v = ~v & SIZE_MASK[sz];
        logic_flags(c, sz, v);
        return v;
    }
}

static void op_unary(M68k *c, unsigned op)
{
    unsigned sz = (op >> 6) & 3u, m = ea_mode(op & 0x3Fu), r = op & 7u;
    uint32_t a, v;
    if (m == M_DN) {
        set_d(c, r, sz, unary(c, op, sz, D(r) & SIZE_MASK[sz]));
        prefetch(c);
        if (sz == SZ_L) {
            idle(c, 2);
        }
        return;
    }
    a = ea_address(c, m, r, sz);
    v = unary(c, op, sz, read_at(c, a, sz));
    prefetch(c);
    write_low_first(c, a, sz, v);
}

static void op_tst(M68k *c, unsigned op)
{
    unsigned sz = (op >> 6) & 3u;
    logic_flags(c, sz, read_ea(c, ea_mode(op & 0x3Fu), op & 7u, sz));
    prefetch(c);
}

static void op_tas(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu), r = op & 7u;
    uint32_t a;
    uint8_t v;
    if (m == M_DN) {
        logic_flags(c, SZ_B, D(r));
        D(r) |= 0x80u;
        prefetch(c);
        return;
    }
    a = ea_address(c, m, r, SZ_B);
    v = (uint8_t)bus_read(c, a, fc_data(c) | M68K_ACCESS_BYTE | M68K_ACCESS_RMW);
    logic_flags(c, SZ_B, v);
    idle(c, 2);
    if (CORE_LIKELY(c->tas_write)) {
        bus_write(c, a, (uint8_t)(v | 0x80u), fc_data(c) | M68K_ACCESS_BYTE | M68K_ACCESS_RMW);
    } else {
        c->t += 4u * c->unit;
    }
    prefetch(c);
}

static void op_scc(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu), r = op & 7u;
    bool t = cond(c, op >> 8);
    uint32_t a;
    if (m == M_DN) {
        set_d(c, r, SZ_B, t ? 0xFFu : 0);
        prefetch(c);
        if (t) {
            idle(c, 2);
        }
        return;
    }
    a = ea_address(c, m, r, SZ_B);
    rd8(c, a);
    prefetch(c);
    wr8(c, a, t ? 0xFFu : 0);
}

/* ---- Multiplication and division -------------------------------------------------- */

static unsigned ones(uint32_t v)
{
    unsigned n = 0;
    for (; v != 0; v &= v - 1u) {
        n++;
    }
    return n;
}

static void op_mul(M68k *c, unsigned op)
{
    unsigned dr = (op >> 9) & 7u;
    uint32_t s = read_ea(c, ea_mode(op & 0x3Fu), op & 7u, SZ_W), r;
    unsigned n;
    if (op & 0x100u) {   /* MULS: the source's bit changes */
        r = (uint32_t)((int32_t)(int16_t)s * (int32_t)(int16_t)D(dr));
        n = ones((s ^ (s << 1)) & 0xFFFFu);
    } else {
        r = s * (D(dr) & 0xFFFFu);
        n = ones(s);
    }
    D(dr) = r;
    logic_flags(c, SZ_L, r);
    prefetch(c);
    idle(c, 34u + 2u * n);
}

/* DIVU's cycles, quotient bit by quotient bit (Jorge Cwik's analysis). */
static unsigned divu_cycles(uint32_t dividend, uint16_t divisor)
{
    unsigned cycles = 38, i;
    uint32_t hdivisor = (uint32_t)divisor << 16;
    for (i = 0; i < 15u; i++) {
        uint32_t t = dividend;
        dividend <<= 1;
        if (t & 0x80000000u) {
            dividend -= hdivisor;
        } else {
            cycles += 2;
            if (dividend >= hdivisor) {
                dividend -= hdivisor;
                cycles--;
            }
        }
    }
    return cycles * 2u;
}

/* DIVS's cycles: an overflow is found early; else as Jorge Cwik's
 * analysis counts them by the absolute quotient's bits. */
static unsigned divs_cycles(int32_t dividend, int16_t divisor, bool overflow)
{
    unsigned cycles = 6 + (dividend < 0), i;
    uint32_t adividend = dividend < 0 ? 0u - (uint32_t)dividend : (uint32_t)dividend;
    uint32_t adivisor = divisor < 0 ? 0u - (uint32_t)divisor : (uint32_t)divisor;
    uint32_t aquot;
    if (overflow) {
        return (cycles + 2u) * 2u;
    }
    aquot = adividend / adivisor;
    cycles += 55;
    if (divisor >= 0) {
        cycles = dividend >= 0 ? cycles - 1u : cycles + 1u;
    }
    for (i = 0; i < 15u; i++) {
        if (!(aquot & 0x8000u)) {
            cycles++;
        }
        aquot <<= 1;
    }
    return cycles * 2u;
}

/* Division by zero: CHK's frame, the next instruction's address. */
static void divide_by_zero(M68k *c)
{
    SR &= (uint16_t)~(FN | FZ | FV | FC);
    idle(c, 8);
    exception(c, M68K_VECTOR_ZERO_DIVIDE, PC + 2u);
}

static void op_divu(M68k *c, unsigned op)
{
    unsigned dr = (op >> 9) & 7u;
    uint32_t s = read_ea(c, ea_mode(op & 0x3Fu), op & 7u, SZ_W), dividend = D(dr), q;
    if (s == 0) {
        divide_by_zero(c);
        return;
    }
    if ((dividend >> 16) >= s) {
        SR = (uint16_t)((SR & ~FC) | FV);   /* N and Z kept */
        idle(c, 6);
        prefetch(c);
        return;
    }
    q = dividend / s;
    D(dr) = ((dividend % s) << 16) | q;
    logic_flags(c, SZ_W, q);
    idle(c, divu_cycles(dividend, (uint16_t)s) - 4u);
    prefetch(c);
}

static void op_divs(M68k *c, unsigned op)
{
    unsigned dr = (op >> 9) & 7u, cycles;
    uint32_t s = read_ea(c, ea_mode(op & 0x3Fu), op & 7u, SZ_W);
    int32_t dividend = (int32_t)D(dr), q, rem;
    int16_t divisor = (int16_t)s;
    if (s == 0) {
        divide_by_zero(c);
        return;
    }
    if (dividend == INT32_MIN && divisor == -1) {
        q = 0x8000;   /* overflows */
        rem = 0;
    } else {
        q = dividend / divisor;
        rem = dividend % divisor;
    }
    cycles = divs_cycles(dividend, divisor, q < -0x8000 || q > 0x7FFF);
    if (q < -0x8000 || q > 0x7FFF) {
        SR = (uint16_t)((SR & ~FC) | FV);   /* N and Z kept */
        idle(c, cycles - 4u);
        prefetch(c);
        return;
    }
    D(dr) = ((uint32_t)rem << 16) | ((uint32_t)q & 0xFFFFu);
    logic_flags(c, SZ_W, (uint32_t)q);
    idle(c, cycles - 4u);
    prefetch(c);
}

static void op_chk(M68k *c, unsigned op)
{
    uint32_t s = read_ea(c, ea_mode(op & 0x3Fu), op & 7u, SZ_W);
    int16_t bound = (int16_t)s, v = (int16_t)D((op >> 9) & 7u);
    unsigned f = SR & (FX | FN | 0xFF00u);   /* N kept when it does not trap */
    if (v == 0) {
        f |= FZ;
    }
    prefetch(c);
    if (v > bound) {   /* compared first, then the sign */
        SR = (uint16_t)((f & ~FN) | (v < 0 ? FN : 0u));
        idle(c, 4);
        exception(c, M68K_VECTOR_CHK, PC);
        return;
    }
    idle(c, 2);
    if (v < 0) {
        SR = (uint16_t)(f | FN);
        idle(c, 4);
        exception(c, M68K_VECTOR_CHK, PC);
        return;
    }
    SR = (uint16_t)f;
    idle(c, 4);
}

/* ---- Bits ------------------------------------------------------------------------------ */

/* BTST, BCHG, BCLR, BSET by bits 7-6 on `v`'s bit `bit`. */
static uint32_t bit_op(M68k *c, unsigned op, uint32_t v, unsigned bit)
{
    uint32_t mask = 1u << bit;
    SR = (uint16_t)((v & mask) ? SR & ~FZ : SR | FZ);
    switch ((op >> 6) & 3u) {
    case 1:
        return v ^ mask;
    case 2:
        return v & ~mask;
    case 3:
        return v | mask;
    default:
        return v;
    }
}

static void bit_common(M68k *c, unsigned op, unsigned bit)
{
    unsigned m = ea_mode(op & 0x3Fu), r = op & 7u, kind = (op >> 6) & 3u;
    uint32_t a, v;
    if (m == M_DN) {
        bit &= 31u;
        D(r) = bit_op(c, op, D(r), bit);
        prefetch(c);
        if (kind == 0) {
            idle(c, 2);
        } else if (kind == 2) {
            idle(c, bit < 16u ? 4u : 6u);
        } else {
            idle(c, bit < 16u ? 2u : 4u);
        }
        return;
    }
    if (m == M_IMM) {   /* BTST Dn,#imm */
        v = ext(c) & 0xFFu;
        bit_op(c, op, v, bit & 7u);
        prefetch(c);
        idle(c, 2);
        return;
    }
    a = ea_address(c, m, r, SZ_B);
    v = read_at(c, a, SZ_B);
    v = bit_op(c, op, v, bit & 7u);
    prefetch(c);
    if (kind != 0) {
        wr8(c, a, (uint8_t)v);
    }
}

static void op_bit_reg(M68k *c, unsigned op)
{
    bit_common(c, op, D((op >> 9) & 7u));
}

static void op_bit_imm(M68k *c, unsigned op)
{
    bit_common(c, op, ext(c));
}

/* ---- Shifts and rotations -------------------------------------------------------------- */

/* ASd, LSd, ROXd, ROd (`kind` 0-3) of `count` steps; left if `left`. */
static uint32_t shift(M68k *c, unsigned kind, bool left, unsigned sz, uint32_t v, unsigned count)
{
    uint32_t m = SIZE_MASK[sz], msb = SIZE_MSB[sz];
    unsigned f = SR & (FX | 0xFF00u), carry = 0, i;
    bool x = (SR & FX) != 0, overflow = false;
    v &= m;
    for (i = 0; i < count; i++) {
        uint32_t out = left ? (v & msb) != 0 : v & 1u;
        uint32_t in;
        switch (kind) {
        case 0:   /* AS */
            in = left ? 0u : (v & msb) != 0;
            break;
        case 1:   /* LS */
            in = 0;
            break;
        case 2:   /* ROX */
            in = x;
            break;
        default:   /* RO */
            in = out;
            break;
        }
        v = left ? ((v << 1) | in) & m : (v >> 1) | (in ? msb : 0u);
        if (kind == 0 && left && ((v & msb) != 0) != (out != 0)) {
            overflow = true;
        }
        carry = out;
        if (kind != 3) {
            x = out != 0;
        }
    }
    if (count != 0 && kind != 3) {
        f = (f & ~FX) | (x ? FX : 0u);
    }
    if (kind == 2) {
        carry = x;
    } else if (count == 0) {
        carry = 0;
    } else if (kind == 0 && !left && count > 8u << sz) {
        carry = 0;   /* ASR past the operand's size leaves C and X clear, as the vectors */
        f &= ~FX;
    }
    if (carry) {
        f |= FC;
    }
    if (overflow) {
        f |= FV;
    }
    if (v & msb) {
        f |= FN;
    }
    if (v == 0) {
        f |= FZ;
    }
    SR = (uint16_t)f;
    return v;
}

static void op_shift_reg(M68k *c, unsigned op)
{
    unsigned sz = (op >> 6) & 3u, r = op & 7u, count = (op >> 9) & 7u;
    if (op & 0x20u) {
        count = D(count) & 63u;
    } else if (count == 0) {
        count = 8;
    }
    set_d(c, r, sz, shift(c, (op >> 3) & 3u, (op & 0x100u) != 0, sz, D(r), count));
    prefetch(c);
    idle(c, (sz == SZ_L ? 4u : 2u) + 2u * count);
}

static void op_shift_mem(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu);
    uint32_t a = ea_address(c, m, op & 7u, SZ_W);
    uint32_t v = shift(c, (op >> 9) & 3u, (op & 0x100u) != 0, SZ_W, rd16(c, a), 1);
    prefetch(c);
    wr16(c, a, (uint16_t)v);
}

/* ---- Program flow ---------------------------------------------------------------------- */

static void op_bcc(M68k *c, unsigned op)
{
    uint32_t base = PC + 2u, disp = sext8(op);
    if (cond(c, op >> 8)) {
        if ((op & 0xFFu) == 0) {
            disp = sext16(c->r.irc);
        }
        idle(c, 2);
        jump(c, base + disp);
        prefetch(c);
        return;
    }
    idle(c, 4);
    if ((op & 0xFFu) == 0) {
        ext(c);
    }
    prefetch(c);
}

static void op_bsr(M68k *c, unsigned op)
{
    uint32_t base = PC + 2u, disp = sext8(op), ret = base;
    if ((op & 0xFFu) == 0) {
        disp = sext16(c->r.irc);
        ret += 2;
    }
    idle(c, 2);
    A(7) -= 4;
    wr16(c, A(7), (uint16_t)(ret >> 16));
    wr16(c, A(7) + 2u, (uint16_t)ret);
    jump(c, base + disp);
    prefetch(c);
}

static void op_dbcc(M68k *c, unsigned op)
{
    unsigned r = op & 7u;
    uint32_t base = PC + 2u;
    uint16_t counter;
    if (cond(c, op >> 8)) {
        idle(c, 4);
        ext(c);
        prefetch(c);
        return;
    }
    idle(c, 2);
    counter = (uint16_t)(D(r) - 1u);
    set_d(c, r, SZ_W, counter);
    if (counter != 0xFFFFu) {
        jump(c, base + sext16(c->r.irc));
        prefetch(c);
        return;
    }
    fetch(c, base + sext16(c->r.irc));
    ext(c);
    prefetch(c);
}

/* JMP's and JSR's target: the extension words taken from IRC without
 * refilling it (the jump refills it), with their internal cycles. */
static uint32_t jump_target(M68k *c, unsigned m, unsigned r)
{
    uint32_t a;
    switch (m) {
    case M_AI:
        return A(r);
    case M_DI:
        idle(c, 2);
        return A(r) + sext16(c->r.irc);
    case M_IX:
        idle(c, 6);
        a = A(r);
        break;
    case M_AW:
        idle(c, 2);
        return sext16(c->r.irc);
    case M_AL:
        a = (uint32_t)ext(c) << 16;
        return a | c->r.irc;
    case M_PCDI:
        idle(c, 2);
        return PC + 2u + sext16(c->r.irc);
    default:   /* M_PCIX */
        idle(c, 6);
        a = PC + 2u;
        break;
    }
    {
        uint16_t e = c->r.irc;
        unsigned xr = (e >> 12) & 7u;
        uint32_t x = (e & 0x8000u) ? A(xr) : D(xr);
        if (!(e & 0x0800u)) {
            x = sext16(x);
        }
        return a + x + sext8(e);
    }
}

/* The words JMP and JSR take: 1 for the opcode, plus their extension's. */
static const uint8_t JUMP_WORDS[M_BAD] = { 1, 1, 1, 1, 1, 2, 2, 2, 3, 2, 2, 1 };

static void op_jmp(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu);
    jump(c, jump_target(c, m, op & 7u));
    prefetch(c);
}

static void op_jsr(M68k *c, unsigned op)
{
    unsigned m = ea_mode(op & 0x3Fu);
    uint32_t ret = PC + 2u * JUMP_WORDS[m];
    uint32_t target = jump_target(c, m, op & 7u);
    jump(c, target);
    A(7) -= 4;
    wr16(c, A(7), (uint16_t)(ret >> 16));
    wr16(c, A(7) + 2u, (uint16_t)ret);
    prefetch(c);
}

static void op_rts(M68k *c, unsigned op)
{
    uint32_t target;
    CORE_UNUSED(op);
    target = (uint32_t)rd16(c, A(7)) << 16;
    target |= rd16(c, A(7) + 2u);
    A(7) += 4;
    jump(c, target);
    prefetch(c);
}

static void op_rtr(M68k *c, unsigned op)
{
    uint32_t target;
    uint16_t ccr;
    CORE_UNUSED(op);
    target = (uint32_t)rd16(c, A(7) + 2u) << 16;
    ccr = rd16(c, A(7));
    target |= rd16(c, A(7) + 4u);
    A(7) += 6;
    set_ccr(c, ccr);
    jump(c, target);
    prefetch(c);
}

static void op_rte(M68k *c, unsigned op)
{
    uint32_t target, sp;
    uint16_t sr;
    CORE_UNUSED(op);
    if (privilege_violated(c)) {
        return;
    }
    sp = A(7);
    target = (uint32_t)rd16(c, sp + 2u) << 16;
    sr = rd16(c, sp);
    target |= rd16(c, sp + 4u);
    A(7) = sp + 6u;
    set_sr(c, sr);
    jump(c, target);
    prefetch(c);
}

static void op_link(M68k *c, unsigned op)
{
    unsigned r = op & 7u;
    uint32_t disp = sext16(ext(c));
    A(7) -= 4;
    wr16(c, A(7), (uint16_t)(A(r) >> 16));
    wr16(c, A(7) + 2u, (uint16_t)A(r));
    A(r) = A(7);
    A(7) += disp;
    prefetch(c);
}

static void op_unlk(M68k *c, unsigned op)
{
    unsigned r = op & 7u;
    uint32_t v;
    A(7) = A(r);
    v = (uint32_t)rd16(c, A(7)) << 16;
    v |= rd16(c, A(7) + 2u);
    A(7) += 4;
    A(r) = v;
    prefetch(c);
}

static void op_trap(M68k *c, unsigned op)
{
    idle(c, 4);
    exception(c, M68K_VECTOR_TRAP + (op & 15u), PC + 2u);
}

static void op_trapv(M68k *c, unsigned op)
{
    CORE_UNUSED(op);
    prefetch(c);
    if (SR & FV) {
        exception(c, M68K_VECTOR_TRAPV, PC);
    }
}

static void op_nop(M68k *c, unsigned op)
{
    CORE_UNUSED(op);
    prefetch(c);
}

static void op_reset(M68k *c, unsigned op)
{
    CORE_UNUSED(op);
    if (privilege_violated(c)) {
        return;
    }
    idle(c, 4);
    if (c->bus.reset != NULL) {
        c->bus.reset(c->bus.user, c);
    }
    idle(c, 124);
    prefetch(c);
}

static void op_stop(M68k *c, unsigned op)
{
    CORE_UNUSED(op);
    if (privilege_violated(c)) {
        return;
    }
    set_sr(c, ext(c));
    c->stopped = true;
}

/* ---- The decode table ------------------------------------------------------------------- */

typedef void (*M68kOp)(M68k *c, unsigned op);

/* An instruction's encodings: the opcode's bits under `mask` equal to
 * `match`, its effective address (bits 5-0) one of `ea`'s modes (0: no
 * effective address there) and MOVE's destination (bits 11-6) one of
 * `ea2`'s. The first that matches decodes; entry 0 is the default. */
typedef struct Pattern {
    uint16_t mask, match, ea, ea2;
    M68kOp   fn;
} Pattern;

#define SIZES3(mask, match, ea, fn) \
    { mask, (match), ea, 0, fn }, { mask, (match) | 0x40u, ea, 0, fn }, \
    { mask, (match) | 0x80u, ea, 0, fn }

static const Pattern PATTERNS[] = {
    { 0x0000, 0x0000, 0, 0, op_illegal },
    /* 0000 */
    { 0xFFFF, 0x003C, 0, 0, op_imm_sr }, { 0xFFFF, 0x007C, 0, 0, op_imm_sr },
    { 0xFFFF, 0x023C, 0, 0, op_imm_sr }, { 0xFFFF, 0x027C, 0, 0, op_imm_sr },
    { 0xFFFF, 0x0A3C, 0, 0, op_imm_sr }, { 0xFFFF, 0x0A7C, 0, 0, op_imm_sr },
    SIZES3(0xFFC0, 0x0000, EA_DATA_ALT, op_alu_imm),
    SIZES3(0xFFC0, 0x0200, EA_DATA_ALT, op_alu_imm),
    SIZES3(0xFFC0, 0x0400, EA_DATA_ALT, op_alu_imm),
    SIZES3(0xFFC0, 0x0600, EA_DATA_ALT, op_alu_imm),
    SIZES3(0xFFC0, 0x0A00, EA_DATA_ALT, op_alu_imm),
    SIZES3(0xFFC0, 0x0C00, EA_DATA_ALT, op_alu_imm),
    { 0xF138, 0x0108, 0, 0, op_movep },
    { 0xF1C0, 0x0100, EA_DATA, 0, op_bit_reg },
    { 0xF1C0, 0x0140, EA_DATA_ALT, 0, op_bit_reg },
    { 0xF1C0, 0x0180, EA_DATA_ALT, 0, op_bit_reg },
    { 0xF1C0, 0x01C0, EA_DATA_ALT, 0, op_bit_reg },
    { 0xFFC0, 0x0800, EA_DATA & ~EA_IMM, 0, op_bit_imm },
    { 0xFFC0, 0x0840, EA_DATA_ALT, 0, op_bit_imm },
    { 0xFFC0, 0x0880, EA_DATA_ALT, 0, op_bit_imm },
    { 0xFFC0, 0x08C0, EA_DATA_ALT, 0, op_bit_imm },
    /* 0001-0011 */
    { 0xF1C0, 0x2040, EA_ALL, 0, op_movea }, { 0xF1C0, 0x3040, EA_ALL, 0, op_movea },
    { 0xF000, 0x1000, EA_DATA, EA_DATA_ALT, op_move },
    { 0xF000, 0x2000, EA_ALL, EA_DATA_ALT, op_move },
    { 0xF000, 0x3000, EA_ALL, EA_DATA_ALT, op_move },
    /* 0100 */
    SIZES3(0xFFC0, 0x4000, EA_DATA_ALT, op_unary),
    { 0xFFC0, 0x40C0, EA_DATA_ALT, 0, op_move_from_sr },
    { 0xF1C0, 0x4180, EA_DATA, 0, op_chk },
    { 0xF1C0, 0x41C0, EA_CONTROL, 0, op_lea },
    SIZES3(0xFFC0, 0x4200, EA_DATA_ALT, op_unary),
    SIZES3(0xFFC0, 0x4400, EA_DATA_ALT, op_unary),
    { 0xFFC0, 0x44C0, EA_DATA, 0, op_move_to_ccr },
    SIZES3(0xFFC0, 0x4600, EA_DATA_ALT, op_unary),
    { 0xFFC0, 0x46C0, EA_DATA, 0, op_move_to_sr },
    { 0xFFC0, 0x4800, EA_DATA_ALT, 0, op_nbcd },
    { 0xFFF8, 0x4840, 0, 0, op_swap },
    { 0xFFC0, 0x4840, EA_CONTROL, 0, op_pea },
    { 0xFFF8, 0x4880, 0, 0, op_ext }, { 0xFFF8, 0x48C0, 0, 0, op_ext },
    { 0xFF80, 0x4880, EA_CTRL_ALT | EA_PD, 0, op_movem_to_mem },
    { 0xFFFF, 0x4AFC, 0, 0, op_illegal },
    SIZES3(0xFFC0, 0x4A00, EA_DATA_ALT, op_tst),
    { 0xFFC0, 0x4AC0, EA_DATA_ALT, 0, op_tas },
    { 0xFF80, 0x4C80, EA_CONTROL | EA_PI, 0, op_movem_from_mem },
    { 0xFFF0, 0x4E40, 0, 0, op_trap },
    { 0xFFF8, 0x4E50, 0, 0, op_link }, { 0xFFF8, 0x4E58, 0, 0, op_unlk },
    { 0xFFF0, 0x4E60, 0, 0, op_move_usp },
    { 0xFFFF, 0x4E70, 0, 0, op_reset }, { 0xFFFF, 0x4E71, 0, 0, op_nop },
    { 0xFFFF, 0x4E72, 0, 0, op_stop }, { 0xFFFF, 0x4E73, 0, 0, op_rte },
    { 0xFFFF, 0x4E75, 0, 0, op_rts }, { 0xFFFF, 0x4E76, 0, 0, op_trapv },
    { 0xFFFF, 0x4E77, 0, 0, op_rtr },
    { 0xFFC0, 0x4E80, EA_CONTROL, 0, op_jsr }, { 0xFFC0, 0x4EC0, EA_CONTROL, 0, op_jmp },
    /* 0101 */
    { 0xF0F8, 0x50C8, 0, 0, op_dbcc },
    { 0xF0C0, 0x50C0, EA_DATA_ALT, 0, op_scc },
    { 0xF0C0, 0x5000, EA_DATA_ALT, 0, op_addq },
    { 0xF0C0, 0x5040, EA_ALTERABLE, 0, op_addq },
    { 0xF0C0, 0x5080, EA_ALTERABLE, 0, op_addq },
    /* 0110, 0111 */
    { 0xFF00, 0x6100, 0, 0, op_bsr },
    { 0xF000, 0x6000, 0, 0, op_bcc },
    { 0xF100, 0x7000, 0, 0, op_moveq },
    /* 1000 */
    { 0xF1C0, 0x80C0, EA_DATA, 0, op_divu }, { 0xF1C0, 0x81C0, EA_DATA, 0, op_divs },
    { 0xF1F0, 0x8100, 0, 0, op_extend },
    SIZES3(0xF1C0, 0x8000, EA_DATA, op_alu_to_reg),
    SIZES3(0xF1C0, 0x8100, EA_MEM_ALT, op_alu_to_mem),
    /* 1001 */
    { 0xF1C0, 0x90C0, EA_ALL, 0, op_alu_address }, { 0xF1C0, 0x91C0, EA_ALL, 0, op_alu_address },
    { 0xF130, 0x9100, 0, 0, op_extend },
    { 0xF1C0, 0x9000, EA_DATA, 0, op_alu_to_reg },
    { 0xF1C0, 0x9040, EA_ALL, 0, op_alu_to_reg }, { 0xF1C0, 0x9080, EA_ALL, 0, op_alu_to_reg },
    SIZES3(0xF1C0, 0x9100, EA_MEM_ALT, op_alu_to_mem),
    /* 1010 */
    { 0xF000, 0xA000, 0, 0, op_line_a },
    /* 1011 */
    { 0xF1C0, 0xB0C0, EA_ALL, 0, op_alu_address }, { 0xF1C0, 0xB1C0, EA_ALL, 0, op_alu_address },
    { 0xF138, 0xB108, 0, 0, op_cmpm },
    { 0xF1C0, 0xB000, EA_DATA, 0, op_alu_to_reg },
    { 0xF1C0, 0xB040, EA_ALL, 0, op_alu_to_reg }, { 0xF1C0, 0xB080, EA_ALL, 0, op_alu_to_reg },
    SIZES3(0xF1C0, 0xB100, EA_DATA_ALT, op_alu_to_mem),
    /* 1100 */
    { 0xF1C0, 0xC0C0, EA_DATA, 0, op_mul }, { 0xF1C0, 0xC1C0, EA_DATA, 0, op_mul },
    { 0xF1F0, 0xC100, 0, 0, op_extend },
    { 0xF1F8, 0xC140, 0, 0, op_exg }, { 0xF1F8, 0xC148, 0, 0, op_exg },
    { 0xF1F8, 0xC188, 0, 0, op_exg },
    SIZES3(0xF1C0, 0xC000, EA_DATA, op_alu_to_reg),
    SIZES3(0xF1C0, 0xC100, EA_MEM_ALT, op_alu_to_mem),
    /* 1101 */
    { 0xF1C0, 0xD0C0, EA_ALL, 0, op_alu_address }, { 0xF1C0, 0xD1C0, EA_ALL, 0, op_alu_address },
    { 0xF130, 0xD100, 0, 0, op_extend },
    { 0xF1C0, 0xD000, EA_DATA, 0, op_alu_to_reg },
    { 0xF1C0, 0xD040, EA_ALL, 0, op_alu_to_reg }, { 0xF1C0, 0xD080, EA_ALL, 0, op_alu_to_reg },
    SIZES3(0xF1C0, 0xD100, EA_MEM_ALT, op_alu_to_mem),
    /* 1110 */
    { 0xF8C0, 0xE0C0, EA_MEM_ALT, 0, op_shift_mem },
    { 0xF0C0, 0xE000, 0, 0, op_shift_reg }, { 0xF0C0, 0xE040, 0, 0, op_shift_reg },
    { 0xF0C0, 0xE080, 0, 0, op_shift_reg },
    /* 1111 */
    { 0xF000, 0xF000, 0, 0, op_line_f },
};

static bool ea_allowed(unsigned allowed, unsigned field)
{
    unsigned m = ea_mode(field);
    return allowed == 0 || (m != M_BAD && (allowed & (1u << m)) != 0);
}

static void build_decode(M68k *c)
{
    unsigned op, i;
    for (op = 0; op < 0x10000u; op++) {
        c->decode[op] = 0;
        for (i = 1; i < CORE_ARRAY_COUNT(PATTERNS); i++) {
            const Pattern *p = &PATTERNS[i];
            if ((op & p->mask) == p->match && ea_allowed(p->ea, op & 0x3Fu) &&
                ea_allowed(p->ea2, ((op >> 3) & 0x38u) | ((op >> 9) & 7u))) {
                c->decode[op] = (uint8_t)i;
                break;
            }
        }
    }
}
