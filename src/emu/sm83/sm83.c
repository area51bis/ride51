/*
 * emu/sm83/sm83.c - The SM83 interpreter (see sm83.h).
 *
 * The opcodes' quarters by their two high bits: 40h-7Fh are LD r,r'
 * (76h HALT) and 80h-BFh the ALU on A, each written once over the
 * register code (B C D E H L (HL) A, an 8-bit register by its byte in
 * Sm83Regs); 00h-3Fh by their low three bits (a column of the same
 * operation); C0h-FFh by opcode. CB's opcodes: the rotates and shifts,
 * BIT, RES, SET over the register code.
 *
 * Each machine cycle is one call: rd and wr (an access), idle (an
 * internal cycle). The cycles of each instruction are Gekkio's ("Game
 * Boy: Complete Technical Reference"), as SingleStepTests' vectors
 * check them.
 */
#include "emu/sm83/sm83.h"

#include "core/assert.h"

#include <stddef.h>
#include <string.h>

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#  error "Sm83Pair assumes a little-endian host"
#endif

#define A  c->r.af.b.h
#define F  c->r.af.b.l
#define HL c->r.hl.w
#define SP c->r.sp
#define PC c->r.pc

#define FC SM83_FLAG_C
#define FH SM83_FLAG_H
#define FN SM83_FLAG_N
#define FZ SM83_FLAG_Z

#define IO_PAGE 0xFF00u

/* An 8-bit register by its code (B C D E H L - A): its byte in Sm83Regs. */
static const uint8_t REG_BYTE[8] = { 1, 0, 3, 2, 5, 4, 0, 7 };

/* A 16-bit register by its code: BC DE HL SP (LD, INC, DEC, ADD) and
 * BC DE HL AF (PUSH, POP), by its word in Sm83Regs. */
#define WORD_OF(member) (offsetof(Sm83Regs, member) / sizeof(uint16_t))
static const uint8_t PAIR_OFFSET[4] = { WORD_OF(bc), WORD_OF(de), WORD_OF(hl), WORD_OF(sp) };
static const uint8_t STACK_OFFSET[4] = { WORD_OF(bc), WORD_OF(de), WORD_OF(hl), WORD_OF(af) };

/* A condition by its code (NZ Z NC C): the flag tested and its value. */
static const uint8_t COND_MASK[4] = { FZ, FZ, FC, FC };
static const uint8_t COND_WANT[4] = { 0, FZ, 0, FC };

#define REG8(c, code) (((uint8_t *)&(c)->r)[REG_BYTE[code]])
#define PAIR(c, table, code) (((uint16_t *)&(c)->r)[(table)[code]])

/* What service() lets the run do. */
#define SERVICE_AGAIN 0u   /* look again (time passed, an interrupt was taken) */
#define SERVICE_RUN   1u   /* run the instruction at PC */
#define SERVICE_BUG   2u   /* run it, its fetch leaving PC where it is (the HALT bug) */

/* ---- Bus ------------------------------------------------------------------------ */

CORE_FORCE_INLINE uint8_t rd(Sm83 *c, uint16_t address)
{
    const uint8_t *page = c->read[address >> SM83_PAGE_SHIFT];
    uint8_t v;
    if (CORE_LIKELY(page != NULL)) {
        v = page[address & SM83_PAGE_MASK];
    } else {
        v = c->bus.read(c->bus.user, c, address);
    }
    c->t += c->unit;
    return v;
}

CORE_FORCE_INLINE void wr(Sm83 *c, uint16_t address, uint8_t value)
{
    uint8_t *page = c->write[address >> SM83_PAGE_SHIFT];
    if (CORE_LIKELY(page != NULL)) {
        page[address & SM83_PAGE_MASK] = value;
    } else {
        c->bus.write(c->bus.user, c, address, value);
    }
    c->t += c->unit;
}

CORE_FORCE_INLINE void idle(Sm83 *c)
{
    c->t += c->unit;
}

CORE_FORCE_INLINE uint8_t imm(Sm83 *c)
{
    return rd(c, PC++);
}

CORE_FORCE_INLINE uint16_t imm16(Sm83 *c)
{
    uint8_t lo = imm(c);
    return (uint16_t)(lo | imm(c) << 8);
}

CORE_FORCE_INLINE void push16(Sm83 *c, uint16_t value)
{
    wr(c, --SP, (uint8_t)(value >> 8));
    wr(c, --SP, (uint8_t)value);
}

CORE_FORCE_INLINE uint16_t pop16(Sm83 *c)
{
    uint8_t lo = rd(c, SP++);
    return (uint16_t)(lo | rd(c, SP++) << 8);
}

/* ---- Interrupts ----------------------------------------------------------------- */

static void update_int(Sm83 *c)
{
    if (c->ime && (c->ie & c->iflags & SM83_INT_MASK) != 0) {
        c->pending |= SM83_PENDING_INT;
    } else {
        c->pending &= (uint8_t)~SM83_PENDING_INT;
    }
}

static void update_idle(Sm83 *c)
{
    if (c->halted || c->stopped || c->locked) {
        c->pending |= SM83_PENDING_IDLE;
    } else {
        c->pending &= (uint8_t)~SM83_PENDING_IDLE;
    }
}

static void update_raise_min(Sm83 *c)
{
    uint32_t min = SM83_NEVER;
    unsigned i;
    for (i = 0; i < SM83_INT_COUNT; i++) {
        if (c->raise_at[i] < min) {
            min = c->raise_at[i];
        }
    }
    c->raise_min = min;
}

/* The IF bits whose time has come by `t`. */
static void raise_due(Sm83 *c)
{
    unsigned i;
    if (c->t < c->raise_min) {
        return;
    }
    for (i = 0; i < SM83_INT_COUNT; i++) {
        if (c->raise_at[i] <= c->t) {
            c->iflags |= (uint8_t)(1u << i);
            c->raise_at[i] = SM83_NEVER;
        }
    }
    update_raise_min(c);
    update_int(c);
}

/* The dispatch: two internal cycles, PC pushed, the vector chosen from IE
 * as it is after the high byte's write and IF after the low byte's (none
 * left: PC 0000h, the cancel), a cycle to jump. */
static void dispatch(Sm83 *c)
{
    uint16_t pc = PC;
    unsigned bits, n = 0;
    uint16_t vector = 0;
    if (c->pending & SM83_PENDING_HALT_BUG) {    /* the fetch it replaces had not counted */
        pc--;
        c->pending &= (uint8_t)~SM83_PENDING_HALT_BUG;
    }
    idle(c);
    idle(c);
    wr(c, --SP, (uint8_t)(pc >> 8));
    bits = c->ie;
    wr(c, --SP, (uint8_t)pc);
    raise_due(c);
    bits &= c->iflags & SM83_INT_MASK;
    if (bits != 0) {
        while (!(bits & 1u << n)) {
            n++;
        }
        vector = (uint16_t)(0x40u + 8u * n);
        c->iflags &= (uint8_t)~(1u << n);
    }
    c->ime = false;
    c->pending &= (uint8_t)~(SM83_PENDING_EI | SM83_PENDING_EI_NEXT);
    update_int(c);
    PC = vector;
    c->interrupts++;
    idle(c);
    if (c->bus.interrupt != NULL) {
        c->bus.interrupt(c->bus.user, c, vector);
    }
}

/* `t` on by whole machine cycles to `target` (not past the run's limit's cycle). */
static void wait_until(Sm83 *c, uint32_t target)
{
    if (target > c->limit) {
        target = c->limit;
    }
    if (target > c->t) {
        c->t += (target - c->t + c->unit - 1u) / c->unit * c->unit;
    }
}

/* Before an instruction when `pending` or a raise's time asks: SERVICE_*. */
static unsigned service(Sm83 *c)
{
    raise_due(c);
    if (c->pending & SM83_PENDING_IDLE) {
        if (c->locked || c->stopped) {
            wait_until(c, c->limit);
            return SERVICE_AGAIN;
        }
        if ((c->ie & c->iflags & SM83_INT_MASK) == 0) {
            wait_until(c, c->raise_min);
            return SERVICE_AGAIN;
        }
        c->halted = false;                       /* woken at the cycle the time ends in */
        update_idle(c);
    }
    if (c->pending & SM83_PENDING_EI_NEXT) {
        c->ime = true;
        c->pending &= (uint8_t)~SM83_PENDING_EI_NEXT;
        update_int(c);
    }
    if (c->pending & SM83_PENDING_INT) {
        dispatch(c);
        return SERVICE_AGAIN;
    }
    if (c->pending & SM83_PENDING_EI) {
        c->pending = (uint8_t)((c->pending & ~SM83_PENDING_EI) | SM83_PENDING_EI_NEXT);
    }
    return (c->pending & SM83_PENDING_HALT_BUG) ? SERVICE_BUG : SERVICE_RUN;
}

static void halt(Sm83 *c)
{
    raise_due(c);
    if (!c->ime && (c->ie & c->iflags & SM83_INT_MASK) != 0) {
        c->pending |= SM83_PENDING_HALT_BUG;    /* not halted: the next byte read twice */
        return;
    }
    c->halted = true;
    update_idle(c);
}

/* ---- Operations ----------------------------------------------------------------- */

/* The ALU on A by its code (ADD ADC SUB SBC AND XOR OR CP). H and C from
 * the bits that carried or borrowed into bits 4 and 8. */
static void alu(Sm83 *c, unsigned op, uint8_t v)
{
    unsigned a = A, r, f;
    switch (op) {
    case 4: r = a & v; f = FH; break;
    case 5: r = a ^ v; f = 0; break;
    case 6: r = a | v; f = 0; break;
    default: {
        bool sub = op >= 2u;
        unsigned in = ((op == 1u || op == 3u) && (F & FC)) ? 1u : 0u;
        r = sub ? a - v - in : a + v + in;
        f = (sub ? FN : 0u) | ((a ^ v ^ r) & 0x10u ? FH : 0u) | (r & 0x100u ? FC : 0u);
        break;
    }
    }
    r &= 0xFFu;
    F = (uint8_t)(f | (r == 0 ? FZ : 0u));
    if (op != 7u) {
        A = (uint8_t)r;
    }
}

/* The rotates and shifts by their code (RLC RRC RL RR SLA SRA SWAP SRL). */
static uint8_t shift(Sm83 *c, unsigned op, uint8_t v)
{
    unsigned in = (F & FC) ? 1u : 0u, out, r;
    switch (op) {
    case 0: out = v >> 7; r = (unsigned)v << 1 | out; break;
    case 1: out = v & 1u; r = v >> 1 | out << 7; break;
    case 2: out = v >> 7; r = (unsigned)v << 1 | in; break;
    case 3: out = v & 1u; r = v >> 1 | in << 7; break;
    case 4: out = v >> 7; r = (unsigned)v << 1; break;
    case 5: out = v & 1u; r = v >> 1 | (v & 0x80u); break;
    case 6: out = 0; r = v >> 4 | (unsigned)v << 4; break;
    default: out = v & 1u; r = v >> 1; break;
    }
    r &= 0xFFu;
    F = (uint8_t)((r == 0 ? FZ : 0u) | (out ? FC : 0u));
    return (uint8_t)r;
}

static void daa(Sm83 *c)
{
    unsigned a = A, f = F;
    if (!(f & FN)) {
        if ((f & FC) || a > 0x99u) {
            a += 0x60u;
            f |= FC;
        }
        if ((f & FH) || (a & 0x0Fu) > 9u) {
            a += 0x06u;
        }
    } else {
        if (f & FC) {
            a -= 0x60u;
        }
        if (f & FH) {
            a -= 0x06u;
        }
    }
    A = (uint8_t)a;
    F = (uint8_t)((f & (FN | FC)) | (A == 0 ? FZ : 0u));
}

/* SP + a signed byte: H and C from the low byte's unsigned sum. */
static uint16_t sp_plus(Sm83 *c, uint8_t e)
{
    unsigned sp = SP;
    F = (uint8_t)((((sp & 0x0Fu) + (e & 0x0Fu)) > 0x0Fu ? FH : 0u) |
                  (((sp & 0xFFu) + e) > 0xFFu ? FC : 0u));
    return (uint16_t)(sp + (unsigned)(int8_t)e);
}

CORE_FORCE_INLINE bool cond(const Sm83 *c, unsigned code)
{
    return (c->r.af.b.l & COND_MASK[code]) == COND_WANT[code];
}

CORE_FORCE_INLINE uint8_t get_r(Sm83 *c, unsigned code)
{
    return code == 6 ? rd(c, HL) : REG8(c, code);
}

CORE_FORCE_INLINE void set_r(Sm83 *c, unsigned code, uint8_t v)
{
    if (code == 6) {
        wr(c, HL, v);
    } else {
        REG8(c, code) = v;
    }
}

static void lock(Sm83 *c)
{
    c->locked = true;
    update_idle(c);
}

/* ---- Instructions --------------------------------------------------------------- */

static void exec_cb(Sm83 *c)
{
    unsigned op = imm(c), code = op & 7u, n = op >> 3 & 7u;
    uint8_t v = get_r(c, code);
    switch (op >> 6) {
    case 0: v = shift(c, n, v); break;
    case 1: F = (uint8_t)((F & FC) | FH | ((v >> n & 1u) ? 0u : FZ)); return;
    case 2: v &= (uint8_t)~(1u << n); break;
    default: v |= (uint8_t)(1u << n); break;
    }
    set_r(c, code, v);
}

/* 00h-3Fh, by column. */
static void exec_low(Sm83 *c, unsigned op)
{
    unsigned k = op >> 4 & 3u, code = op >> 3 & 7u;
    switch (op & 7u) {
    case 0:
        if (op >= 0x18u) {                       /* JR e, JR cc,e */
            uint8_t e = imm(c);
            if (op == 0x18u || cond(c, code & 3u)) {
                idle(c);
                PC = (uint16_t)(PC + (unsigned)(int8_t)e);
            }
        } else if (op == 0x08u) {                /* LD (nn),SP */
            uint16_t nn = imm16(c);
            wr(c, nn, (uint8_t)SP);
            wr(c, (uint16_t)(nn + 1u), (uint8_t)(SP >> 8));
        } else if (op == 0x10u) {                /* STOP */
            if (c->bus.stop != NULL) {
                c->bus.stop(c->bus.user, c);
            }
        }                                        /* 00h NOP */
        return;
    case 1:
        if (op & 8u) {                           /* ADD HL,rr */
            unsigned hl = HL, rr = PAIR(c, PAIR_OFFSET, k);
            idle(c);
            F = (uint8_t)((F & FZ) | (((hl & 0xFFFu) + (rr & 0xFFFu)) > 0xFFFu ? FH : 0u) |
                          (hl + rr > 0xFFFFu ? FC : 0u));
            HL = (uint16_t)(hl + rr);
        } else {                                 /* LD rr,nn */
            PAIR(c, PAIR_OFFSET, k) = imm16(c);
        }
        return;
    case 2: {                                    /* LD (rr),A and LD A,(rr): BC DE HL+ HL- */
        uint16_t address = k < 2u ? PAIR(c, PAIR_OFFSET, k) : HL;
        if (op & 8u) {
            A = rd(c, address);
        } else {
            wr(c, address, A);
        }
        if (k == 2u) {
            HL++;
        } else if (k == 3u) {
            HL--;
        }
        return;
    }
    case 3:                                      /* INC rr, DEC rr */
        idle(c);
        PAIR(c, PAIR_OFFSET, k) = (uint16_t)(PAIR(c, PAIR_OFFSET, k) + ((op & 8u) ? 0xFFFFu : 1u));
        return;
    case 4: {                                    /* INC r */
        uint8_t v = get_r(c, code);
        F = (uint8_t)((F & FC) | ((uint8_t)(v + 1u) == 0 ? FZ : 0u) |
                      ((v & 0x0Fu) == 0x0Fu ? FH : 0u));
        set_r(c, code, (uint8_t)(v + 1u));
        return;
    }
    case 5: {                                    /* DEC r */
        uint8_t v = get_r(c, code);
        F = (uint8_t)((F & FC) | FN | (v == 1u ? FZ : 0u) | ((v & 0x0Fu) == 0 ? FH : 0u));
        set_r(c, code, (uint8_t)(v - 1u));
        return;
    }
    case 6:                                      /* LD r,n */
        set_r(c, code, imm(c));
        return;
    default:
        switch (code) {
        case 4: daa(c); return;
        case 5: A = (uint8_t)~A; F |= FN | FH; return;                       /* CPL */
        case 6: F = (uint8_t)((F & FZ) | FC); return;                        /* SCF */
        case 7: F = (uint8_t)((F & FZ) | ((F & FC) ^ FC)); return;           /* CCF */
        default: A = shift(c, code, A); F &= (uint8_t)~FZ; return;           /* RLCA ... RRA */
        }
    }
}

/* C0h-FFh. */
static void exec_high(Sm83 *c, unsigned op)
{
    unsigned code = op >> 3 & 3u;
    switch (op) {
    case 0xC0: case 0xC8: case 0xD0: case 0xD8:  /* RET cc */
        idle(c);
        if (cond(c, code)) {
            PC = pop16(c);
            idle(c);
        }
        return;
    case 0xC1: case 0xD1: case 0xE1: case 0xF1: {    /* POP rr */
        uint16_t v = pop16(c);
        PAIR(c, STACK_OFFSET, op >> 4 & 3u) = op == 0xF1u ? (uint16_t)(v & 0xFFF0u) : v;
        return;
    }
    case 0xC2: case 0xCA: case 0xD2: case 0xDA: {    /* JP cc,nn */
        uint16_t nn = imm16(c);
        if (cond(c, code)) {
            idle(c);
            PC = nn;
        }
        return;
    }
    case 0xC3: {                                     /* JP nn */
        uint16_t nn = imm16(c);
        idle(c);
        PC = nn;
        return;
    }
    case 0xC4: case 0xCC: case 0xD4: case 0xDC: {    /* CALL cc,nn */
        uint16_t nn = imm16(c);
        if (cond(c, code)) {
            idle(c);
            push16(c, PC);
            PC = nn;
        }
        return;
    }
    case 0xC5: case 0xD5: case 0xE5: case 0xF5:      /* PUSH rr */
        idle(c);
        push16(c, PAIR(c, STACK_OFFSET, op >> 4 & 3u));
        return;
    case 0xC6: case 0xCE: case 0xD6: case 0xDE:      /* ALU A,n */
    case 0xE6: case 0xEE: case 0xF6: case 0xFE:
        alu(c, op >> 3 & 7u, imm(c));
        return;
    case 0xC7: case 0xCF: case 0xD7: case 0xDF:      /* RST n */
    case 0xE7: case 0xEF: case 0xF7: case 0xFF:
        idle(c);
        push16(c, PC);
        PC = (uint16_t)(op & 0x38u);
        return;
    case 0xC9:                                       /* RET */
    case 0xD9:                                       /* RETI: IME at once */
        PC = pop16(c);
        idle(c);
        if (op == 0xD9u) {
            c->ime = true;
            update_int(c);
        }
        return;
    case 0xCB:
        exec_cb(c);
        return;
    case 0xCD: {                                     /* CALL nn */
        uint16_t nn = imm16(c);
        idle(c);
        push16(c, PC);
        PC = nn;
        return;
    }
    case 0xE0:                                       /* LDH (n),A */
        wr(c, (uint16_t)(IO_PAGE | imm(c)), A);
        return;
    case 0xF0:                                       /* LDH A,(n) */
        A = rd(c, (uint16_t)(IO_PAGE | imm(c)));
        return;
    case 0xE2:                                       /* LD (C),A */
        wr(c, (uint16_t)(IO_PAGE | c->r.bc.b.l), A);
        return;
    case 0xF2:                                       /* LD A,(C) */
        A = rd(c, (uint16_t)(IO_PAGE | c->r.bc.b.l));
        return;
    case 0xE8: {                                     /* ADD SP,e */
        uint8_t e = imm(c);
        idle(c);
        idle(c);
        SP = sp_plus(c, e);
        return;
    }
    case 0xF8: {                                     /* LD HL,SP+e */
        uint8_t e = imm(c);
        idle(c);
        HL = sp_plus(c, e);
        return;
    }
    case 0xE9:                                       /* JP HL */
        PC = HL;
        return;
    case 0xF9:                                       /* LD SP,HL */
        idle(c);
        SP = HL;
        return;
    case 0xEA:                                       /* LD (nn),A */
        wr(c, imm16(c), A);
        return;
    case 0xFA:                                       /* LD A,(nn) */
        A = rd(c, imm16(c));
        return;
    case 0xF3:                                       /* DI */
        c->ime = false;
        c->pending &= (uint8_t)~(SM83_PENDING_EI | SM83_PENDING_EI_NEXT);
        update_int(c);
        return;
    case 0xFB:                                       /* EI: IME after the next instruction */
        c->pending |= SM83_PENDING_EI;
        return;
    default:                                         /* D3 DB DD E3 E4 EB EC ED F4 FC FD */
        lock(c);
        return;
    }
}

static void execute(Sm83 *c, unsigned op)
{
    switch (op >> 6) {
    case 0:
        exec_low(c, op);
        return;
    case 1:
        if (op == 0x76u) {
            halt(c);
        } else {
            set_r(c, op >> 3 & 7u, get_r(c, op & 7u));
        }
        return;
    case 2:
        alu(c, op >> 3 & 7u, get_r(c, op & 7u));
        return;
    default:
        exec_high(c, op);
        return;
    }
}

/* ---- Run ------------------------------------------------------------------------ */

/* At a marked address: true to run the instruction, false if the run
 * stops (then `*stopped`) or PC moved (look again). */
static bool check_mark(Sm83 *c, bool *stopped)
{
    uint16_t pc = PC;
    if (c->bus.mark == NULL || c->bus.mark(c->bus.user, c) == SM83_MARK_STOP) {
        *stopped = true;
        return false;
    }
    return PC == pc;
}

Sm83Stop sm83_run(Sm83 *c, uint32_t limit)
{
    bool skip = c->skip_mark;
    c->skip_mark = false;
    c->stop_requested = false;
    c->limit = limit;
    while (c->t < c->limit) {
        unsigned how = SERVICE_RUN;
        uint8_t op;
        if (CORE_UNLIKELY(c->pending != 0 || c->t >= c->raise_min)) {
            how = service(c);
            if (how == SERVICE_AGAIN) {
                skip = false;
                continue;
            }
        }
        if (CORE_UNLIKELY(c->mark_count != 0) && !skip &&
            (c->marks[PC >> 3] >> (PC & 7u)) & 1u) {
            bool stopped = false;
            if (!check_mark(c, &stopped)) {
                if (stopped) {
                    return SM83_STOP_MARK;
                }
                continue;
            }
        }
        skip = false;
        op = rd(c, PC);
        if (CORE_LIKELY(how == SERVICE_RUN)) {
            PC++;
        } else {
            c->pending &= (uint8_t)~SM83_PENDING_HALT_BUG;
        }
        execute(c, op);
    }
    return c->stop_requested ? SM83_STOP_REQUEST : SM83_STOP_LIMIT;
}

/* ---- API ---------------------------------------------------------------------------- */

void sm83_init(Sm83 *c, const Sm83Bus *bus)
{
    memset(c, 0, sizeof *c);
    c->bus = *bus;
    c->unit = 1;
    sm83_reset(c);
}

void sm83_reset(Sm83 *c)
{
    unsigned i;
    PC = 0;
    c->ime = false;
    c->ie = 0;
    c->iflags = 0;
    c->halted = false;
    c->stopped = false;
    c->locked = false;
    c->pending = 0;
    for (i = 0; i < SM83_INT_COUNT; i++) {
        c->raise_at[i] = SM83_NEVER;
    }
    c->raise_min = SM83_NEVER;
}

void sm83_map(Sm83 *c, unsigned page, const uint8_t *read, uint8_t *write)
{
    CORE_ASSERT(page < SM83_PAGE_COUNT);
    CORE_ASSERT(read != NULL || c->bus.read != NULL);
    CORE_ASSERT(write != NULL || c->bus.write != NULL);
    c->read[page] = read;
    c->write[page] = write;
}

void sm83_request_stop(Sm83 *c)
{
    c->stop_requested = true;
    c->limit = 0;
}

void sm83_raise_at(Sm83 *c, unsigned source, uint32_t at)
{
    CORE_ASSERT(source < SM83_INT_COUNT);
    raise_due(c);                            /* a time come by now is not replaced */
    if (at <= c->t) {
        c->iflags |= (uint8_t)(1u << source);
        at = SM83_NEVER;
    }
    c->raise_at[source] = at;
    update_raise_min(c);
    update_int(c);
}

uint8_t sm83_if(Sm83 *c)
{
    raise_due(c);
    return c->iflags;
}

void sm83_set_if(Sm83 *c, uint8_t value)
{
    raise_due(c);
    c->iflags = (uint8_t)(value & SM83_INT_MASK);
    update_int(c);
}

void sm83_set_ie(Sm83 *c, uint8_t value)
{
    c->ie = value;
    update_int(c);
}

void sm83_set_ime(Sm83 *c, bool enabled)
{
    c->ime = enabled;
    c->pending &= (uint8_t)~(SM83_PENDING_EI | SM83_PENDING_EI_NEXT);
    update_int(c);
}

void sm83_set_stopped(Sm83 *c, bool stopped)
{
    c->stopped = stopped;
    update_idle(c);
}

static uint32_t rebased(uint32_t time, uint32_t units)
{
    if (time == SM83_NEVER) {
        return time;
    }
    return time > units ? time - units : 0;
}

void sm83_rebase(Sm83 *c, uint32_t units)
{
    unsigned i;
    c->t -= units;
    c->limit = rebased(c->limit, units);
    for (i = 0; i < SM83_INT_COUNT; i++) {
        c->raise_at[i] = rebased(c->raise_at[i], units);
    }
    update_raise_min(c);
}

void sm83_set_mark(Sm83 *c, uint16_t address, bool marked)
{
    uint8_t bit_mask = (uint8_t)(1u << (address & 7u));
    bool was = (c->marks[address >> 3] & bit_mask) != 0;
    if (was == marked) {
        return;
    }
    if (marked) {
        c->marks[address >> 3] |= bit_mask;
        c->mark_count++;
    } else {
        c->marks[address >> 3] &= (uint8_t)~bit_mask;
        c->mark_count--;
    }
}

void sm83_clear_marks(Sm83 *c)
{
    memset(c->marks, 0, sizeof c->marks);
    c->mark_count = 0;
}

bool sm83_is_marked(const Sm83 *c, uint16_t address)
{
    return (c->marks[address >> 3] >> (address & 7u)) & 1u;
}

void sm83_skip_mark(Sm83 *c)
{
    c->skip_mark = true;
}
