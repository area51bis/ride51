/*
 * emu/z80/z80.c - The Z80 interpreter (see z80.h).
 *
 * One switch per opcode table, with the instructions that differ only in
 * a register written once through the REG_n macros. The unprefixed table
 * and the DD/FD tables are the same code (exec_main): it is instantiated
 * with HL, and once more for IX/IY, where H, L and (HL) become IXH, IXL
 * and (IX+d), except next to (HL), where H and L stay H and L.
 *
 * Bus timing follows the Z80's machine cycles: M1 4 T-states, memory 3,
 * I/O 4, and the internal T-states with the address the CPU leaves on the
 * bus (IR after M1, HL, DE, SP or PC as each instruction does), which is
 * what contention needs (06 §2).
 *
 * Flags: bits 3 and 5 as the NMOS Z80 sets them, also for BIT (from MEMPTR
 * or the index address), SCF/CCF (from Q) and the block instructions when
 * they repeat (bits 3 and 5 from PC, the I/O ones' H, P/V and MEMPTR).
 */
#include "emu/z80/z80.h"

#include "core/assert.h"

#include <stddef.h>
#include <string.h>

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#  error "Z80Pair assumes a little-endian host"
#endif

/* ---- Registers and flags ------------------------------------------------- */

#define A  z->r.af.b.h
#define F  z->r.af.b.l
#define B  z->r.bc.b.h
#define C  z->r.bc.b.l
#define D  z->r.de.b.h
#define E  z->r.de.b.l
#define H  z->r.hl.b.h
#define L  z->r.hl.b.l
#define AF z->r.af.w
#define BC z->r.bc.w
#define DE z->r.de.w
#define HL z->r.hl.w
#define SP z->r.sp.w
#define PC z->r.pc.w
#define WZ z->r.wz.w
#define IR ((uint16_t)((z->r.i << 8) | z->r.r))

#define FC Z80_FLAG_C
#define FN Z80_FLAG_N
#define FP Z80_FLAG_P
#define FX Z80_FLAG_X
#define FH Z80_FLAG_H
#define FY Z80_FLAG_Y
#define FZ Z80_FLAG_Z
#define FS Z80_FLAG_S
#define FXY (FX | FY)

/* Sets the flags; Q remembers them (SCF and CCF read Q). */
#define SET_F(v) (F = (uint8_t)(v), z->r.q = F)

/* P/V for even parity. */
#define P2(n) n, n ^ 4, n ^ 4, n
#define P4(n) P2(n), P2(n ^ 4), P2(n ^ 4), P2(n)
#define P6(n) P4(n), P4(n ^ 4), P4(n ^ 4), P4(n)
static const uint8_t PARITY[256] = { P6(4), P6(0), P6(0), P6(4) };

/* S, Z, and bits 5 and 3 of a result. */
CORE_FORCE_INLINE unsigned szxy(unsigned v)
{
    return (v & (FS | FXY)) | (v ? 0u : FZ);
}

CORE_FORCE_INLINE unsigned szxyp(unsigned v)
{
    return szxy(v) | PARITY[v];
}

/* ---- Bus ------------------------------------------------------------------ */

CORE_FORCE_INLINE const Z80Page *page_of(const Z80 *z, uint16_t address)
{
    return &z->page[address >> Z80_PAGE_SHIFT];
}

CORE_FORCE_INLINE void bump_r(Z80 *z)
{
    z->r.r = (uint8_t)((z->r.r & 0x80u) | ((z->r.r + 1u) & 0x7Fu));
}

CORE_FORCE_INLINE uint8_t fetch(Z80 *z)
{
    uint16_t address = PC;
    const Z80Page *p = page_of(z, address);
    uint8_t opcode;
    if (CORE_UNLIKELY(p->hooked)) {
        /* the read after `access`: it may change what the page holds */
        z->bus.access(z->bus.user, z, Z80_ACCESS_FETCH, address, 0);
        opcode = p->read[address & Z80_PAGE_MASK];
        if (z->bus.m1 != NULL) {
            opcode = z->bus.m1(z->bus.user, z, address, opcode);
        }
    } else {
        opcode = p->read[address & Z80_PAGE_MASK];
    }
    z->t += 4;
    z->m1_end = z->t;
    bump_r(z);
    PC = (uint16_t)(address + 1u);
    return opcode;
}

CORE_FORCE_INLINE uint8_t rd(Z80 *z, uint16_t address)
{
    const Z80Page *p = page_of(z, address);
    if (CORE_UNLIKELY(p->hooked)) {
        z->bus.access(z->bus.user, z, Z80_ACCESS_READ, address, 0);
    }
    z->t += 3;
    return p->read[address & Z80_PAGE_MASK];
}

CORE_FORCE_INLINE void wr(Z80 *z, uint16_t address, uint8_t value)
{
    const Z80Page *p = page_of(z, address);
    if (CORE_UNLIKELY(p->hooked)) {
        z->bus.access(z->bus.user, z, Z80_ACCESS_WRITE, address, value);
    }
    z->t += 3;
    if (CORE_LIKELY(p->write != NULL)) {
        p->write[address & Z80_PAGE_MASK] = value;
    }
}

/* `count` internal T-states with `address` on the bus. */
CORE_FORCE_INLINE void internal(Z80 *z, uint16_t address, unsigned count)
{
    const Z80Page *p = page_of(z, address);
    if (CORE_UNLIKELY(p->hooked)) {
        unsigned i;
        for (i = 0; i < count; i++) {
            z->bus.access(z->bus.user, z, Z80_ACCESS_INTERNAL, address, 0);
            z->t += 1;
        }
    } else {
        z->t += count;
    }
}

CORE_FORCE_INLINE uint16_t rd16(Z80 *z, uint16_t address)
{
    unsigned lo = rd(z, address);
    return (uint16_t)(lo | (rd(z, (uint16_t)(address + 1u)) << 8));
}

CORE_FORCE_INLINE uint8_t imm8(Z80 *z)
{
    uint8_t v = rd(z, PC);
    PC++;
    return v;
}

CORE_FORCE_INLINE uint16_t imm16(Z80 *z)
{
    unsigned lo = imm8(z);
    return (uint16_t)(lo | (imm8(z) << 8));
}

CORE_FORCE_INLINE uint8_t port_in(Z80 *z, uint16_t port)
{
    uint8_t v = z->bus.in != NULL ? z->bus.in(z->bus.user, z, port) : 0xFF;
    z->t += 4;
    return v;
}

CORE_FORCE_INLINE void port_out(Z80 *z, uint16_t port, uint8_t value)
{
    if (z->bus.out != NULL) {
        z->bus.out(z->bus.user, z, port, value);
    }
    z->t += 4;
}

CORE_FORCE_INLINE void push(Z80 *z, uint16_t value)
{
    SP--;
    wr(z, SP, (uint8_t)(value >> 8));
    SP--;
    wr(z, SP, (uint8_t)value);
}

CORE_FORCE_INLINE uint16_t pop(Z80 *z)
{
    uint16_t v = rd16(z, SP);
    SP += 2;
    return v;
}

/* ---- Arithmetic ------------------------------------------------------------ */

CORE_FORCE_INLINE void add8(Z80 *z, unsigned v, unsigned carry)
{
    unsigned a = A, r = a + v + carry;
    SET_F(szxy(r & 0xFFu) | ((a ^ v ^ r) & FH) | (((a ^ r) & (v ^ r) & 0x80u) >> 5) |
          (r >> 8));
    A = (uint8_t)r;
}

/* Subtraction's flags; `xy` gives bits 3 and 5 (the result, or CP's operand). */
CORE_FORCE_INLINE unsigned sub8_flags(unsigned a, unsigned v, unsigned r, unsigned xy)
{
    return ((r & 0xFFu) ? 0u : FZ) | (r & FS) | (xy & FXY) | ((a ^ v ^ r) & FH) |
           (((a ^ v) & (a ^ r) & 0x80u) >> 5) | FN | ((r >> 8) & FC);
}

CORE_FORCE_INLINE void sub8(Z80 *z, unsigned v, unsigned carry)
{
    unsigned a = A, r = a - v - carry;
    SET_F(sub8_flags(a, v, r, r));
    A = (uint8_t)r;
}

CORE_FORCE_INLINE void cp8(Z80 *z, unsigned v)
{
    unsigned a = A, r = a - v;
    SET_F(sub8_flags(a, v, r, v));
}

CORE_FORCE_INLINE void and8(Z80 *z, unsigned v)
{
    A = (uint8_t)(A & v);
    SET_F(szxyp(A) | FH);
}

CORE_FORCE_INLINE void xor8(Z80 *z, unsigned v)
{
    A = (uint8_t)(A ^ v);
    SET_F(szxyp(A));
}

CORE_FORCE_INLINE void or8(Z80 *z, unsigned v)
{
    A = (uint8_t)(A | v);
    SET_F(szxyp(A));
}

/* The eight ALU operations by their opcode bits 3-5. */
CORE_FORCE_INLINE void alu(Z80 *z, unsigned op, unsigned v)
{
    switch (op) {
    case 0: add8(z, v, 0); break;
    case 1: add8(z, v, F & FC); break;
    case 2: sub8(z, v, 0); break;
    case 3: sub8(z, v, F & FC); break;
    case 4: and8(z, v); break;
    case 5: xor8(z, v); break;
    case 6: or8(z, v); break;
    default: cp8(z, v); break;
    }
}

CORE_FORCE_INLINE uint8_t inc8(Z80 *z, unsigned v)
{
    unsigned r = (v + 1u) & 0xFFu;
    SET_F((F & FC) | szxy(r) | ((v ^ r) & FH) | (r == 0x80u ? FP : 0u));
    return (uint8_t)r;
}

CORE_FORCE_INLINE uint8_t dec8(Z80 *z, unsigned v)
{
    unsigned r = (v - 1u) & 0xFFu;
    SET_F((F & FC) | FN | szxy(r) | ((v ^ r) & FH) | (r == 0x7Fu ? FP : 0u));
    return (uint8_t)r;
}

CORE_FORCE_INLINE uint16_t add16(Z80 *z, unsigned a, unsigned v)
{
    unsigned r = a + v;
    WZ = (uint16_t)(a + 1u);
    SET_F((F & (FS | FZ | FP)) | ((r >> 8) & FXY) | (((a ^ v ^ r) >> 8) & FH) | (r >> 16));
    return (uint16_t)r;
}

CORE_FORCE_INLINE void adc16(Z80 *z, unsigned v)
{
    unsigned a = HL, r = a + v + (F & FC);
    WZ = (uint16_t)(a + 1u);
    SET_F(((r >> 8) & (FS | FXY)) | ((r & 0xFFFFu) ? 0u : FZ) | (((a ^ v ^ r) >> 8) & FH) |
          (((a ^ r) & (v ^ r) & 0x8000u) >> 13) | (r >> 16));
    HL = (uint16_t)r;
}

CORE_FORCE_INLINE void sbc16(Z80 *z, unsigned v)
{
    unsigned a = HL, r = a - v - (F & FC);
    WZ = (uint16_t)(a + 1u);
    SET_F(((r >> 8) & (FS | FXY)) | ((r & 0xFFFFu) ? 0u : FZ) | (((a ^ v ^ r) >> 8) & FH) |
          (((a ^ v) & (a ^ r) & 0x8000u) >> 13) | FN | ((r >> 16) & FC));
    HL = (uint16_t)r;
}

/* The CB rotations and shifts by opcode bits 3-5: RLC RRC RL RR SLA SRA SLL SRL. */
CORE_FORCE_INLINE uint8_t rot(Z80 *z, unsigned op, unsigned v)
{
    unsigned r, c;
    switch (op) {
    case 0: c = v >> 7; r = (v << 1) | c; break;
    case 1: c = v & 1u; r = (v >> 1) | (c << 7); break;
    case 2: c = v >> 7; r = (v << 1) | (F & FC); break;
    case 3: c = v & 1u; r = (v >> 1) | ((F & FC) << 7); break;
    case 4: c = v >> 7; r = v << 1; break;
    case 5: c = v & 1u; r = (v >> 1) | (v & 0x80u); break;
    case 6: c = v >> 7; r = (v << 1) | 1u; break;
    default: c = v & 1u; r = v >> 1; break;
    }
    r &= 0xFFu;
    SET_F(szxyp(r) | c);
    return (uint8_t)r;
}

/* BIT n,v; bits 3 and 5 come from `xy`. */
CORE_FORCE_INLINE void bit(Z80 *z, unsigned n, unsigned v, unsigned xy)
{
    unsigned r = v & (1u << n);
    SET_F((F & FC) | FH | (xy & FXY) | (r ? (r & FS) : (FZ | FP)));
}

CORE_FORCE_INLINE void rotate_a(Z80 *z, unsigned r, unsigned c)
{
    A = (uint8_t)r;
    SET_F((F & (FS | FZ | FP)) | (A & FXY) | c);
}

CORE_FORCE_INLINE void daa(Z80 *z)
{
    unsigned a = A, diff = 0, c = F & FC, h;
    if ((F & FH) || (a & 0x0Fu) > 9) {
        diff = 0x06;
    }
    if (c || a > 0x99) {
        diff |= 0x60;
        c = FC;
    }
    if (F & FN) {
        h = ((F & FH) && (a & 0x0Fu) < 6) ? FH : 0u;
        A = (uint8_t)(a - diff);
    } else {
        h = ((a & 0x0Fu) > 9) ? FH : 0u;
        A = (uint8_t)(a + diff);
    }
    SET_F(szxyp(A) | (F & FN) | h | c);
}

/* SCF and CCF: bits 3 and 5 from A, or-ed with F's unless the instruction
 * before set the flags (Q). */
CORE_FORCE_INLINE unsigned scf_xy(Z80 *z)
{
    return ((z->last_q ^ F) | A) & FXY;
}

CORE_FORCE_INLINE bool condition(Z80 *z, unsigned cc)
{
    static const uint8_t MASK[4] = { FZ, FC, FP, FS };
    bool set = (F & MASK[cc >> 1]) != 0;
    return (cc & 1u) ? set : !set;
}

/* ---- Block instructions ------------------------------------------------------ */

/* A repeating block instruction goes back to itself; bits 3 and 5 then come
 * from PC's high byte. */
CORE_FORCE_INLINE void block_repeat(Z80 *z)
{
    PC -= 2;
    WZ = (uint16_t)(PC + 1u);
    F = (uint8_t)((F & ~FXY) | ((PC >> 8) & FXY));
    z->r.q = F;
}

/* LDI/LDD (`step` +1/-1), repeated by LDIR/LDDR. */
CORE_FORCE_INLINE void ld_block(Z80 *z, unsigned step, bool repeat)
{
    uint8_t v = rd(z, HL);
    unsigned n;
    wr(z, DE, v);
    internal(z, DE, 2);
    BC--;
    n = v + A;
    SET_F((F & (FS | FZ | FC)) | (BC ? FP : 0u) | (n & FX) | ((n & 0x02u) << 4));
    if (repeat && BC != 0) {
        internal(z, DE, 5);
        block_repeat(z);
    }
    HL = (uint16_t)(HL + step);
    DE = (uint16_t)(DE + step);
}

/* CPI/CPD, repeated by CPIR/CPDR. */
CORE_FORCE_INLINE void cp_block(Z80 *z, unsigned step, bool repeat)
{
    uint8_t v = rd(z, HL);
    unsigned r = (A - v) & 0xFFu, flags, n;
    internal(z, HL, 5);
    BC--;
    flags = (F & FC) | FN | (r & FS) | (r ? 0u : FZ) | ((A ^ v ^ r) & FH) | (BC ? FP : 0u);
    n = r - ((flags & FH) ? 1u : 0u);
    SET_F(flags | (n & FX) | ((n & 0x02u) << 4));
    WZ = (uint16_t)(WZ + step);
    if (repeat && BC != 0 && r != 0) {
        internal(z, HL, 5);
        block_repeat(z);
    }
    HL = (uint16_t)(HL + step);
}

/* Flags of INI/IND/OUTI/OUTD from the byte moved and `k` (its sum with C±1
 * or L). A repeat changes them as the CPU does while it goes back (David
 * Banks, 2018): bits 3 and 5 from PC, and H and P/V from B moved one step
 * further in the direction the carry and the byte's bit 7 give. */
CORE_FORCE_INLINE void io_block_flags(Z80 *z, unsigned v, unsigned k, bool repeating)
{
    unsigned p = (k & 7u) ^ B;
    unsigned flags = szxy(B) | ((v & 0x80u) ? FN : 0u) | (k > 0xFFu ? (FH | FC) : 0u);
    if (!repeating) {
        SET_F(flags | PARITY[p]);
        return;
    }
    flags = (flags & ~(FXY | FH)) | (((PC - 2u) >> 8) & FXY);
    if (!(flags & FC)) {
        p ^= B & 7u;
    } else if (v & 0x80u) {
        p ^= (B - 1u) & 7u;
        flags |= (B & 0x0Fu) == 0x00u ? FH : 0u;
    } else {
        p ^= (B + 1u) & 7u;
        flags |= (B & 0x0Fu) == 0x0Fu ? FH : 0u;
    }
    SET_F(flags | PARITY[p & 0xFFu]);
}

/* The I/O block instructions going back to themselves: MEMPTR = PC + 1
 * (found in 2022-2023). */
CORE_FORCE_INLINE void io_block_repeat(Z80 *z)
{
    PC -= 2;
    WZ = (uint16_t)(PC + 1u);
}

/* INI/IND, repeated by INIR/INDR. */
CORE_FORCE_INLINE void in_block(Z80 *z, unsigned step, bool repeat)
{
    uint8_t v;
    bool again;
    internal(z, IR, 1);
    v = port_in(z, BC);
    wr(z, HL, v);
    WZ = (uint16_t)(BC + step);
    B--;
    again = repeat && B != 0;
    io_block_flags(z, v, v + ((C + step) & 0xFFu), again);
    if (again) {
        internal(z, HL, 5);
        io_block_repeat(z);
    }
    HL = (uint16_t)(HL + step);
}

/* OUTI/OUTD, repeated by OTIR/OTDR. */
CORE_FORCE_INLINE void out_block(Z80 *z, unsigned step, bool repeat)
{
    uint8_t v;
    bool again;
    internal(z, IR, 1);
    v = rd(z, HL);
    B--;
    WZ = (uint16_t)(BC + step);
    port_out(z, BC, v);
    HL = (uint16_t)(HL + step);
    again = repeat && B != 0;
    io_block_flags(z, v, v + L, again);
    if (again) {
        internal(z, BC, 5);
        io_block_repeat(z);
    }
}

/* ---- Register tables ------------------------------------------------------- */

/* 8-bit registers by their opcode number (6, (HL), has no entry). */
static const size_t REG8[8] = {
    offsetof(Z80, r.bc.b.h), offsetof(Z80, r.bc.b.l), offsetof(Z80, r.de.b.h),
    offsetof(Z80, r.de.b.l), offsetof(Z80, r.hl.b.h), offsetof(Z80, r.hl.b.l), 0,
    offsetof(Z80, r.af.b.h)
};

CORE_FORCE_INLINE uint8_t *reg8(Z80 *z, unsigned n)
{
    return (uint8_t *)z + REG8[n];
}

/* ---- CB, DDCB/FDCB --------------------------------------------------------- */

static void exec_cb(Z80 *z)
{
    unsigned op = fetch(z), y = (op >> 3) & 7u, n = op & 7u, v, r;
    if (n != 6) {
        uint8_t *reg = reg8(z, n);
        v = *reg;
        switch (op >> 6) {
        case 0: *reg = rot(z, y, v); break;
        case 1: bit(z, y, v, v); break;
        case 2: *reg = (uint8_t)(v & ~(1u << y)); break;
        default: *reg = (uint8_t)(v | (1u << y)); break;
        }
        return;
    }
    v = rd(z, HL);
    internal(z, HL, 1);
    switch (op >> 6) {
    case 0: r = rot(z, y, v); break;
    case 1: bit(z, y, v, z->r.wz.b.h); return;
    case 2: r = v & ~(1u << y); break;
    default: r = v | (1u << y); break;
    }
    wr(z, HL, (uint8_t)r);
}

static void exec_xycb(Z80 *z, uint16_t base)
{
    uint16_t address = (uint16_t)(base + (int8_t)imm8(z));
    unsigned op = rd(z, PC), y = (op >> 3) & 7u, n = op & 7u, v, r;
    internal(z, PC, 2);
    PC++;
    WZ = address;
    v = rd(z, address);
    internal(z, address, 1);
    switch (op >> 6) {
    case 0: r = rot(z, y, v); break;
    case 1: bit(z, y, v, address >> 8); return;
    case 2: r = v & ~(1u << y); break;
    default: r = v | (1u << y); break;
    }
    wr(z, address, (uint8_t)r);
    if (n != 6) {
        *reg8(z, n) = (uint8_t)r;
    }
}

/* ---- ED ------------------------------------------------------------------------ */

static uint16_t *pair16(Z80 *z, unsigned p)
{
    switch (p) {
    case 0: return &BC;
    case 1: return &DE;
    case 2: return &HL;
    default: return &SP;
    }
}

static void exec_ed(Z80 *z)
{
    unsigned op = fetch(z), y = (op >> 3) & 7u, p = y >> 1;
    uint16_t address;
    uint8_t v;
    if (op < 0x40 || op >= 0xC0) {
        return;                                   /* NOP (8 T-states) */
    }
    if (op < 0x80) {
        switch (op & 7u) {
        case 0:                                   /* IN r,(C); IN F,(C) */
            v = port_in(z, BC);
            WZ = (uint16_t)(BC + 1u);
            SET_F((F & FC) | szxyp(v));
            if (y != 6) {
                *reg8(z, y) = v;
            }
            return;
        case 1:                                   /* OUT (C),r; OUT (C),0 */
            port_out(z, BC, y != 6 ? *reg8(z, y) : 0);
            WZ = (uint16_t)(BC + 1u);
            return;
        case 2:                                   /* SBC/ADC HL,rr */
            internal(z, IR, 7);
            if (y & 1u) {
                adc16(z, *pair16(z, p));
            } else {
                sbc16(z, *pair16(z, p));
            }
            return;
        case 3:                                   /* LD (nn),rr; LD rr,(nn) */
            address = imm16(z);
            if (y & 1u) {
                *pair16(z, p) = rd16(z, address);
            } else {
                uint16_t value = *pair16(z, p);
                wr(z, address, (uint8_t)value);
                wr(z, (uint16_t)(address + 1u), (uint8_t)(value >> 8));
            }
            WZ = (uint16_t)(address + 1u);
            return;
        case 4:                                   /* NEG */
            v = A;
            A = 0;
            sub8(z, v, 0);
            return;
        case 5:                                   /* RETN, RETI */
            z->r.iff1 = z->r.iff2;
            PC = pop(z);
            WZ = PC;
            return;
        case 6: {                                 /* IM */
            static const uint8_t MODE[8] = { 0, 0, 1, 2, 0, 0, 1, 2 };
            z->r.im = MODE[y];
            return;
        }
        default:
            break;
        }
        switch (y) {
        case 0:                                                             /* LD I,A */
            internal(z, IR, 1);
            z->r.i = A;
            if (z->bus.i_written != NULL) {
                z->bus.i_written(z->bus.user, z);
            }
            return;
        case 1: internal(z, IR, 1); z->r.r = A; return;                   /* LD R,A */
        case 2: case 3:                                                     /* LD A,I/R */
            internal(z, IR, 1);
            A = y == 2 ? z->r.i : z->r.r;
            SET_F((F & FC) | szxy(A) | (z->r.iff2 ? FP : 0u));
            z->pending |= Z80_PENDING_LDAIR;
            return;
        case 4:                                                             /* RRD */
        case 5:                                                             /* RLD */
            v = rd(z, HL);
            internal(z, HL, 4);
            if (y == 4) {
                wr(z, HL, (uint8_t)((A << 4) | (v >> 4)));
                A = (uint8_t)((A & 0xF0u) | (v & 0x0Fu));
            } else {
                wr(z, HL, (uint8_t)((v << 4) | (A & 0x0Fu)));
                A = (uint8_t)((A & 0xF0u) | (v >> 4));
            }
            WZ = (uint16_t)(HL + 1u);
            SET_F((F & FC) | szxyp(A));
            return;
        default:
            return;                               /* ED 77, ED 7F: NOP */
        }
    }
    if ((op & 0xE4u) != 0xA0u) {
        return;                                   /* holes among the block instructions */
    }
    {
        unsigned step = (op & 0x08u) ? 0xFFFFu : 1u;
        bool repeat = (op & 0x10u) != 0;
        switch (op & 3u) {
        case 0: ld_block(z, step, repeat); break;
        case 1: cp_block(z, step, repeat); break;
        case 2: in_block(z, step, repeat); break;
        default: out_block(z, step, repeat); break;
        }
    }
}

/* ---- Unprefixed, DD and FD -------------------------------------------------- */

/* Registers by opcode number in exec_main: 4 and 5 are H and L, or the
 * halves of IX/IY; REGM_n are those next to a memory operand, where 4 and 5
 * are always H and L. */
#define REG_0 B
#define REG_1 C
#define REG_2 D
#define REG_3 E
#define REG_4 xy->b.h
#define REG_5 xy->b.l
#define REG_7 A
#define REGM_0 B
#define REGM_1 C
#define REGM_2 D
#define REGM_3 E
#define REGM_4 H
#define REGM_5 L
#define REGM_7 A

/* The address of (HL), or of (IX+d) with its displacement and the 5
 * internal T-states the CPU spends adding it. */
CORE_FORCE_INLINE uint16_t mem_operand(Z80 *z, const Z80Pair *xy, bool indexed)
{
    uint16_t address;
    if (!indexed) {
        return HL;
    }
    address = (uint16_t)(xy->w + (int8_t)rd(z, PC));
    internal(z, PC, 5);
    PC++;
    WZ = address;
    return address;
}

#define LD_FROM(d, s) case 0x40 + (d) * 8 + (s)
#define LD_ROW(d)                                                                    \
    LD_FROM(d, 0): REG_##d = REG_0; break;                                           \
    LD_FROM(d, 1): REG_##d = REG_1; break;                                           \
    LD_FROM(d, 2): REG_##d = REG_2; break;                                           \
    LD_FROM(d, 3): REG_##d = REG_3; break;                                           \
    LD_FROM(d, 4): REG_##d = REG_4; break;                                           \
    LD_FROM(d, 5): REG_##d = REG_5; break;                                           \
    LD_FROM(d, 6): REGM_##d = rd(z, mem_operand(z, xy, indexed)); break;             \
    LD_FROM(d, 7): REG_##d = REG_7; break

#define ALU_ROW(n)                                                                   \
    case 0x80 + (n) * 8 + 0: alu(z, n, REG_0); break;                                \
    case 0x80 + (n) * 8 + 1: alu(z, n, REG_1); break;                                \
    case 0x80 + (n) * 8 + 2: alu(z, n, REG_2); break;                                \
    case 0x80 + (n) * 8 + 3: alu(z, n, REG_3); break;                                \
    case 0x80 + (n) * 8 + 4: alu(z, n, REG_4); break;                                \
    case 0x80 + (n) * 8 + 5: alu(z, n, REG_5); break;                                \
    case 0x80 + (n) * 8 + 6: alu(z, n, rd(z, mem_operand(z, xy, indexed))); break;   \
    case 0x80 + (n) * 8 + 7: alu(z, n, REG_7); break

#define INC_DEC(n)                                                                   \
    case (n) * 8 + 4: REG_##n = inc8(z, REG_##n); break;                             \
    case (n) * 8 + 5: REG_##n = dec8(z, REG_##n); break

#define LD_IMM(n) case (n) * 8 + 6: REG_##n = (uint8_t)imm8(z); break

/* The 16-bit pairs of opcodes 01-3F and C1-F5 (2 is HL or the index register). */
#define PAIR_0 BC
#define PAIR_1 DE
#define PAIR_2 xy->w
#define PAIR_3 SP
#define PAIR_OPS(p)                                                                  \
    case (p) * 16 + 0x01: PAIR_##p = imm16(z); break;                                \
    case (p) * 16 + 0x03: internal(z, IR, 2); PAIR_##p++; break;                     \
    case (p) * 16 + 0x0B: internal(z, IR, 2); PAIR_##p--; break;                     \
    case (p) * 16 + 0x09: internal(z, IR, 7); xy->w = add16(z, xy->w, PAIR_##p); break

#define STACK_0 BC
#define STACK_1 DE
#define STACK_2 xy->w
#define STACK_3 AF
#define STACK_OPS(p)                                                                 \
    case 0xC1 + (p) * 16: STACK_##p = pop(z); break;                                 \
    case 0xC5 + (p) * 16: internal(z, IR, 1); push(z, STACK_##p); break

#define COND_OPS(cc)                                                                 \
    case 0xC0 + (cc) * 8: /* RET cc */                                               \
        internal(z, IR, 1);                                                          \
        if (condition(z, cc)) {                                                      \
            PC = pop(z);                                                             \
            WZ = PC;                                                                 \
        }                                                                            \
        break;                                                                       \
    case 0xC2 + (cc) * 8: /* JP cc,nn */                                             \
        WZ = imm16(z);                                                               \
        if (condition(z, cc)) {                                                      \
            PC = WZ;                                                                 \
        }                                                                            \
        break;                                                                       \
    case 0xC4 + (cc) * 8: /* CALL cc,nn */                                           \
        call(z, condition(z, cc));                                                   \
        break;                                                                       \
    case 0xC7 + (cc) * 8: /* RST */                                                  \
        internal(z, IR, 1);                                                          \
        push(z, PC);                                                                 \
        PC = (cc) * 8;                                                               \
        WZ = PC;                                                                     \
        if (CORE_UNLIKELY(z->bus.rst != NULL)) {                                     \
            z->bus.rst(z->bus.user, z, (uint8_t)((cc) * 8));                         \
        }                                                                            \
        break

CORE_FORCE_INLINE void jr(Z80 *z, bool taken)
{
    int8_t e = (int8_t)rd(z, PC);
    if (taken) {
        internal(z, PC, 5);
        PC = (uint16_t)(PC + 1 + e);
        WZ = PC;
    } else {
        PC++;
    }
}

CORE_FORCE_INLINE void call(Z80 *z, bool taken)
{
    unsigned lo = imm8(z);
    WZ = (uint16_t)(lo | (rd(z, PC) << 8));
    if (taken) {
        internal(z, PC, 1);
        PC++;
        push(z, PC);
        PC = WZ;
    } else {
        PC++;
    }
}

static void exec_prefixed(Z80 *z, uint8_t prefix);

/* One instruction from its opcode; `indexed` selects IX/IY in `xy`. */
CORE_FORCE_INLINE void exec_main(Z80 *z, unsigned op, Z80Pair *xy, bool indexed)
{
    uint16_t address;
    uint8_t v;
    switch (op) {
    case 0x00: break;                                                   /* NOP */
    case 0x02: WZ = (uint16_t)(((BC + 1u) & 0xFFu) | (A << 8)); wr(z, BC, A); break;
    case 0x12: WZ = (uint16_t)(((DE + 1u) & 0xFFu) | (A << 8)); wr(z, DE, A); break;
    case 0x0A: A = rd(z, BC); WZ = (uint16_t)(BC + 1u); break;
    case 0x1A: A = rd(z, DE); WZ = (uint16_t)(DE + 1u); break;
    PAIR_OPS(0); PAIR_OPS(1); PAIR_OPS(2); PAIR_OPS(3);
    INC_DEC(0); INC_DEC(1); INC_DEC(2); INC_DEC(3); INC_DEC(4); INC_DEC(5); INC_DEC(7);
    LD_IMM(0); LD_IMM(1); LD_IMM(2); LD_IMM(3); LD_IMM(4); LD_IMM(5); LD_IMM(7);
    case 0x34:                                                          /* INC (HL) */
    case 0x35:                                                          /* DEC (HL) */
        address = mem_operand(z, xy, indexed);
        v = rd(z, address);
        internal(z, address, 1);
        wr(z, address, op == 0x34 ? inc8(z, v) : dec8(z, v));
        break;
    case 0x36:                                                          /* LD (HL),n */
        if (indexed) {
            address = (uint16_t)(xy->w + (int8_t)imm8(z));
            WZ = address;
            v = rd(z, PC);
            internal(z, PC, 2);
            PC++;
        } else {
            address = HL;
            v = (uint8_t)imm8(z);
        }
        wr(z, address, v);
        break;
    case 0x07: rotate_a(z, (A << 1) | (A >> 7), A >> 7); break;        /* RLCA */
    case 0x0F: rotate_a(z, (A >> 1) | (A << 7), A & FC); break;        /* RRCA */
    case 0x17: rotate_a(z, (A << 1) | (F & FC), A >> 7); break;        /* RLA */
    case 0x1F: rotate_a(z, (A >> 1) | ((F & FC) << 7), A & FC); break; /* RRA */
    case 0x08: {                                                        /* EX AF,AF' */
        uint16_t t = AF;
        AF = z->r.af2.w;
        z->r.af2.w = t;
        break;
    }
    case 0x10: internal(z, IR, 1); B--; jr(z, B != 0); break;          /* DJNZ */
    case 0x18: jr(z, true); break;
    case 0x20: jr(z, !(F & FZ)); break;
    case 0x28: jr(z, (F & FZ) != 0); break;
    case 0x30: jr(z, !(F & FC)); break;
    case 0x38: jr(z, (F & FC) != 0); break;
    case 0x22:                                                          /* LD (nn),HL */
        address = imm16(z);
        wr(z, address, xy->b.l);
        wr(z, (uint16_t)(address + 1u), xy->b.h);
        WZ = (uint16_t)(address + 1u);
        break;
    case 0x2A:                                                          /* LD HL,(nn) */
        address = imm16(z);
        xy->w = rd16(z, address);
        WZ = (uint16_t)(address + 1u);
        break;
    case 0x32:                                                          /* LD (nn),A */
        address = imm16(z);
        wr(z, address, A);
        WZ = (uint16_t)(((address + 1u) & 0xFFu) | (A << 8));
        break;
    case 0x3A:                                                          /* LD A,(nn) */
        address = imm16(z);
        A = rd(z, address);
        WZ = (uint16_t)(address + 1u);
        break;
    case 0x27: daa(z); break;
    case 0x2F: A = (uint8_t)~A; SET_F((F & (FS | FZ | FP | FC)) | FH | FN | (A & FXY)); break;
    case 0x37: SET_F((F & (FS | FZ | FP)) | FC | scf_xy(z)); break;     /* SCF */
    case 0x3F:                                                          /* CCF */
        SET_F((F & (FS | FZ | FP)) | ((F & FC) ? FH : FC) | scf_xy(z));
        break;
    LD_ROW(0); LD_ROW(1); LD_ROW(2); LD_ROW(3); LD_ROW(4); LD_ROW(5); LD_ROW(7);
    case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x77:
        address = mem_operand(z, xy, indexed);                          /* LD (HL),r */
        wr(z, address, *reg8(z, op & 7u));
        break;
    case 0x76:                                                          /* HALT */
        z->r.halted = true;
        PC--;
        break;
    ALU_ROW(0); ALU_ROW(1); ALU_ROW(2); ALU_ROW(3);
    ALU_ROW(4); ALU_ROW(5); ALU_ROW(6); ALU_ROW(7);
    COND_OPS(0); COND_OPS(1); COND_OPS(2); COND_OPS(3);
    COND_OPS(4); COND_OPS(5); COND_OPS(6); COND_OPS(7);
    STACK_OPS(0); STACK_OPS(1); STACK_OPS(2); STACK_OPS(3);
    case 0xC3: PC = imm16(z); WZ = PC; break;                           /* JP nn */
    case 0xC9: PC = pop(z); WZ = PC; break;                             /* RET */
    case 0xCD: call(z, true); break;
    case 0xCB:
        if (indexed) {
            exec_xycb(z, xy->w);
        } else {
            exec_cb(z);
        }
        break;
    case 0xC6: case 0xCE: case 0xD6: case 0xDE:
    case 0xE6: case 0xEE: case 0xF6: case 0xFE:
        alu(z, (op >> 3) & 7u, imm8(z));
        break;
    case 0xD3:                                                          /* OUT (n),A */
        v = (uint8_t)imm8(z);
        port_out(z, (uint16_t)(v | (A << 8)), A);
        WZ = (uint16_t)(((v + 1u) & 0xFFu) | (A << 8));
        break;
    case 0xDB:                                                          /* IN A,(n) */
        address = (uint16_t)(imm8(z) | (A << 8));
        A = port_in(z, address);
        WZ = (uint16_t)(address + 1u);
        break;
    case 0xD9: {                                                        /* EXX */
        uint16_t t;
        t = BC; BC = z->r.bc2.w; z->r.bc2.w = t;
        t = DE; DE = z->r.de2.w; z->r.de2.w = t;
        t = HL; HL = z->r.hl2.w; z->r.hl2.w = t;
        break;
    }
    case 0xE3: {                                                        /* EX (SP),HL */
        uint16_t t = rd16(z, SP);
        internal(z, (uint16_t)(SP + 1u), 1);
        wr(z, (uint16_t)(SP + 1u), xy->b.h);
        wr(z, SP, xy->b.l);
        internal(z, SP, 2);
        xy->w = t;
        WZ = t;
        break;
    }
    case 0xE9: PC = xy->w; break;                                       /* JP (HL) */
    case 0xEB: {                                                        /* EX DE,HL */
        uint16_t t = DE;
        DE = HL;
        HL = t;
        break;
    }
    case 0xF9: internal(z, IR, 2); SP = xy->w; break;                   /* LD SP,HL */
    case 0xF3: z->r.iff1 = z->r.iff2 = 0; break;                        /* DI */
    case 0xFB:                                                          /* EI */
        z->r.iff1 = z->r.iff2 = 1;
        z->pending |= Z80_PENDING_EI;
        break;
    case 0xED: exec_ed(z); break;
    case 0xDD: case 0xFD: exec_prefixed(z, (uint8_t)op); break;
    default: CORE_ASSERT(!"unreachable"); break;
    }
}

/* After DD or FD: the next opcode with IX or IY. A chain of prefixes is
 * one instruction (no interrupt between them); the last one counts. */
static CORE_NOINLINE void exec_prefixed(Z80 *z, uint8_t prefix)
{
    unsigned op = fetch(z);
    while (op == 0xDD || op == 0xFD) {
        prefix = (uint8_t)op;
        op = fetch(z);
    }
    if (op == 0xED) {
        exec_ed(z);
        return;
    }
    exec_main(z, op, prefix == 0xDD ? &z->r.ix : &z->r.iy, true);
}

/* ---- Interrupts and the run loop ------------------------------------------- */

/* Leaves HALT: the instruction after it is where the CPU returns. */
static void leave_halt(Z80 *z)
{
    if (z->r.halted) {
        z->r.halted = false;
        PC++;
    }
}

static void take_nmi(Z80 *z)
{
    z->pending &= (uint8_t)~Z80_PENDING_NMI;
    z->interrupts++;
    leave_halt(z);
    z->r.iff1 = 0;
    bump_r(z);
    z->t += 5;
    push(z, PC);
    PC = 0x0066;
    WZ = PC;
}

/* The data bus in an interrupt acknowledge, or in a read cycle of the
 * device's instruction in IM 0: FFh when nothing drives it. */
static uint8_t int_bus(Z80 *z)
{
    return z->bus.int_ack != NULL ? z->bus.int_ack(z->bus.user, z) : 0xFF;
}

/* IM 0: the instruction on the bus runs, its acknowledge an M1 cycle of
 * 6 T-states, PC not moved by it. An instruction of one byte runs as it
 * would from memory (RST n: 13 T-states); CALL nn and JP nn, which
 * interrupt controllers give, take their address from the device in two
 * read cycles (19 and 12 T-states), CALL pushing the interrupted PC. */
static void take_im0(Z80 *z, uint8_t op)
{
    bump_r(z);
    z->t += 6;
    if (op == 0xCD || op == 0xC3) {
        unsigned lo = int_bus(z);
        z->t += 3;
        WZ = (uint16_t)(lo | (int_bus(z) << 8));
        z->t += 3;
        if (op == 0xCD) {
            internal(z, PC, 1);
            push(z, PC);
        }
        PC = WZ;
    } else {
        /* any other: a longer one (a prefix, operands) is what no device
         * gives; its further bytes come from memory at PC, as MAME does */
        exec_main(z, op, &z->r.hl, false);
    }
}

static void take_int(Z80 *z)
{
    uint8_t data = int_bus(z);
    z->interrupts++;
    leave_halt(z);
    z->r.iff1 = z->r.iff2 = 0;
    if (z->r.im == 0) {
        take_im0(z, data);
        return;
    }
    bump_r(z);
    z->t += 7;
    push(z, PC);
    PC = z->r.im == 2 ? rd16(z, (uint16_t)((z->r.i << 8) | data)) : 0x0038;
    WZ = PC;
}

/* Before an instruction with something pending; true if it took an
 * interrupt (the loop then looks again before the next instruction). */
static bool check_pending(Z80 *z)
{
    uint8_t pending = z->pending;
    z->pending &= (uint8_t)~(Z80_PENDING_EI | Z80_PENDING_LDAIR);
    if (pending & Z80_PENDING_EI) {
        return false;
    }
    if (pending & Z80_PENDING_NMI) {
        take_nmi(z);
        return true;
    }
    if ((pending & Z80_PENDING_INT) && z->r.iff1) {
        if (pending & Z80_PENDING_LDAIR) {
            F &= (uint8_t)~FP;        /* the NMOS Z80's LD A,I/R bug */
        }
        take_int(z);
        return true;
    }
    return false;
}

/* While halted: M1 cycles that execute nothing, up to the limit. They
 * read the byte after the HALT (the chip's PC is past it; ours stays on
 * the HALT, which is what snapshots and debuggers show). */
static void run_halted(Z80 *z)
{
    uint16_t address = (uint16_t)(PC + 1u);
    const Z80Page *p = page_of(z, address);
    if (p->hooked) {
        z->bus.access(z->bus.user, z, Z80_ACCESS_FETCH, address, 0);
        if (z->bus.m1 != NULL) {
            z->bus.m1(z->bus.user, z, address, p->read[address & Z80_PAGE_MASK]);
        }
        z->t += 4;
        bump_r(z);
    } else {
        uint32_t cycles = (z->limit - z->t + 3u) / 4u;
        z->t += cycles * 4u;
        z->r.r = (uint8_t)((z->r.r & 0x80u) | ((z->r.r + cycles) & 0x7Fu));
    }
    z->m1_end = z->t;
}

/* At a marked address: true to run the instruction, false if the run
 * stops (z80_run then returns Z80_STOP_MARK) or PC moved (look again). */
static bool check_mark(Z80 *z, bool *stopped)
{
    uint16_t pc = PC;
    if (z->bus.mark == NULL || z->bus.mark(z->bus.user, z) == Z80_MARK_STOP) {
        *stopped = true;
        return false;
    }
    return PC == pc;
}

Z80Stop z80_run(Z80 *z, uint32_t limit)
{
    bool skip = z->skip_mark;
    z->skip_mark = false;
    z->stop_requested = false;
    z->limit = limit;
    while (z->t < z->limit) {
        unsigned op;
        if (CORE_UNLIKELY(z->pending) && check_pending(z)) {
            skip = false;
            continue;
        }
        if (CORE_UNLIKELY(z->r.halted)) {
            run_halted(z);
            continue;
        }
        if (CORE_UNLIKELY(z->mark_count != 0) && !skip &&
            (z->marks[PC >> 3] >> (PC & 7u)) & 1u) {
            bool stopped = false;
            if (!check_mark(z, &stopped)) {
                if (stopped) {
                    return Z80_STOP_MARK;
                }
                continue;
            }
        }
        skip = false;
        z->last_q = z->r.q;
        z->r.q = 0;
        op = fetch(z);
        exec_main(z, op, &z->r.hl, false);
    }
    return z->stop_requested ? Z80_STOP_REQUEST : Z80_STOP_LIMIT;
}

/* ---- API ----------------------------------------------------------------------- */

void z80_init(Z80 *z, const Z80Bus *bus)
{
    memset(z, 0, sizeof *z);
    z->bus = *bus;
    z80_reset(z);
}

void z80_reset(Z80 *z)
{
    PC = 0;
    z->r.i = 0;
    z->r.r = 0;
    z->r.iff1 = z->r.iff2 = 0;
    z->r.im = 0;
    z->r.halted = false;
    AF = 0xFFFF;
    SP = 0xFFFF;
    z->r.q = 0;
    z->pending &= (uint8_t)Z80_PENDING_INT;
}

void z80_map(Z80 *z, unsigned page, const uint8_t *read, uint8_t *write, bool hooked)
{
    CORE_ASSERT(page < Z80_PAGE_COUNT);
    CORE_ASSERT(!hooked || z->bus.access != NULL);
    z->page[page].read = read;
    z->page[page].write = write;
    z->page[page].hooked = hooked;
}

void z80_request_stop(Z80 *z)
{
    z->stop_requested = true;
    z->limit = 0;
}

void z80_set_int(Z80 *z, bool asserted)
{
    if (asserted) {
        z->pending |= Z80_PENDING_INT;
    } else {
        z->pending &= (uint8_t)~Z80_PENDING_INT;
    }
}

void z80_nmi(Z80 *z)
{
    z->pending |= Z80_PENDING_NMI;
}

void z80_set_mark(Z80 *z, uint16_t address, bool marked)
{
    uint8_t bit_mask = (uint8_t)(1u << (address & 7u));
    bool was = (z->marks[address >> 3] & bit_mask) != 0;
    if (was == marked) {
        return;
    }
    if (marked) {
        z->marks[address >> 3] |= bit_mask;
        z->mark_count++;
    } else {
        z->marks[address >> 3] &= (uint8_t)~bit_mask;
        z->mark_count--;
    }
}

void z80_clear_marks(Z80 *z)
{
    memset(z->marks, 0, sizeof z->marks);
    z->mark_count = 0;
}

bool z80_is_marked(const Z80 *z, uint16_t address)
{
    return (z->marks[address >> 3] >> (address & 7u)) & 1u;
}

void z80_skip_mark(Z80 *z)
{
    z->skip_mark = true;
}
