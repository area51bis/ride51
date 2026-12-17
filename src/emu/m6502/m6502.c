/*
 * emu/m6502/m6502.c - The 6502 interpreter (see m6502.h).
 *
 * One switch over the 256 opcodes. The 6502's opcodes are regular: an
 * operation's eight addressing modes sit at the same offsets from its
 * base, so each group is written once (ALU_CASES, RMW_CASES...) and an
 * addressing mode is one function that runs the cycles before the
 * operand's access (am_*), as the chip runs them:
 *
 *   zp,X       the operand's byte read again while X is added
 *   abs,X      the address with its page not fixed yet read first: only
 *              if the page changes for a read, always for a write or a
 *              read-modify-write
 *   (zp,X)     the pointer's byte read while X is added
 *   (zp),Y     as abs,Y once the pointer is read
 *   RMW        read, the old value written back, the new value written
 *
 * Interrupts are polled where the 6502 polls them: the next-to-last
 * cycle (`poll`); a taken branch that stays in its page polls one cycle
 * earlier; CLI, SEI and PLP poll with I as it was before them; an
 * interrupt sequence (and BRK's) lets one instruction run before the next.
 */
#include "emu/m6502/m6502.h"

#include "core/assert.h"

#include <string.h>

/* LXA's constant differs from chip to chip: the NMOS 6502's is the one
 * SingleStepTests measured, the 2A03's the one blargg's instr_test checks
 * on an NES (A = X = the operand; 18 §8). */
const M6502Variant m6502_nmos = { "6502", true, 0xEE, false, false };
const M6502Variant m6502_2a03 = { "2A03", false, 0xFF, false, false };
const M6502Variant m6502_sally = { "6502C", true, 0xEE, true, true };

/* ANE's constant: the bits of A that take part (SingleStepTests', both
 * variants). */
#define MAGIC 0xEEu

#define A  c->r.a
#define X  c->r.x
#define Y  c->r.y
#define S  c->r.s
#define P  c->r.p
#define PC c->r.pc

#define FC M6502_FLAG_C
#define FZ M6502_FLAG_Z
#define FI M6502_FLAG_I
#define FD M6502_FLAG_D
#define FB M6502_FLAG_B
#define FU M6502_FLAG_U
#define FV M6502_FLAG_V
#define FN M6502_FLAG_N

#define STACK 0x0100u

/* How the instruction just run polls interrupts, when it is not the usual way. */
#define TWEAK_EARLY  0x01u   /* a taken branch in its page: a cycle earlier */
#define TWEAK_I_LATE 0x02u   /* CLI, SEI, PLP: with I as it was before */
#define TWEAK_NONE   0x04u   /* BRK: one instruction runs first */

/* ---- Bus ------------------------------------------------------------------------ */

static CORE_NOINLINE void halt(M6502 *c, uint16_t address)
{
    c->bus.halt(c->bus.user, c, address);
}

CORE_FORCE_INLINE uint8_t rd(M6502 *c, uint16_t address)
{
    const uint8_t *page;
    uint8_t v;
    if (CORE_UNLIKELY(c->t >= c->halt_at)) {
        halt(c, address);
    }
    page = c->read[address >> M6502_PAGE_SHIFT];
    if (CORE_LIKELY(page != NULL)) {
        v = page[address & M6502_PAGE_MASK];
    } else {
        v = c->bus.read(c->bus.user, c, address);
    }
    c->data = v;
    c->t++;
    return v;
}

CORE_FORCE_INLINE void wr(M6502 *c, uint16_t address, uint8_t value)
{
    uint8_t *page;
    if (CORE_UNLIKELY(c->t >= c->halt_at) && c->variant->halt_writes) {
        c->halt_write = true;
        halt(c, address);
        c->halt_write = false;
    }
    page = c->write[address >> M6502_PAGE_SHIFT];
    if (CORE_LIKELY(page != NULL)) {
        page[address & M6502_PAGE_MASK] = value;
    } else {
        c->bus.write(c->bus.user, c, address, value);
    }
    c->data = value;
    c->t++;
}

CORE_FORCE_INLINE uint8_t fetch(M6502 *c)
{
    return rd(c, PC++);
}

CORE_FORCE_INLINE void push(M6502 *c, uint8_t value)
{
    wr(c, (uint16_t)(STACK | S), value);
    S--;
}

CORE_FORCE_INLINE uint8_t pull(M6502 *c)
{
    S++;
    return rd(c, (uint16_t)(STACK | S));
}

/* The implied instructions' second cycle: the next byte read, PC kept. */
CORE_FORCE_INLINE void idle(M6502 *c)
{
    rd(c, PC);
}

/* ---- Addressing modes: the cycles before the operand's access -------------------- */

CORE_FORCE_INLINE uint16_t am_imm(M6502 *c)
{
    return PC++;
}

CORE_FORCE_INLINE uint16_t am_zp(M6502 *c)
{
    return fetch(c);
}

CORE_FORCE_INLINE uint16_t am_zpi(M6502 *c, uint8_t index)
{
    uint8_t base = fetch(c);
    rd(c, base);
    return (uint8_t)(base + index);
}

CORE_FORCE_INLINE uint16_t am_abs(M6502 *c)
{
    uint16_t lo = fetch(c);
    return (uint16_t)(lo | (fetch(c) << 8));
}

/* The address with the low byte indexed and the page not fixed yet. */
CORE_FORCE_INLINE uint16_t unfixed(uint16_t base, uint16_t address)
{
    return (uint16_t)((base & 0xFF00u) | (address & 0x00FFu));
}

CORE_FORCE_INLINE uint16_t index_read(M6502 *c, uint16_t base, uint8_t index)
{
    uint16_t address = (uint16_t)(base + index);
    if (CORE_UNLIKELY((base ^ address) & 0xFF00u)) {
        rd(c, unfixed(base, address));
    }
    return address;
}

CORE_FORCE_INLINE uint16_t index_write(M6502 *c, uint16_t base, uint8_t index)
{
    uint16_t address = (uint16_t)(base + index);
    rd(c, unfixed(base, address));
    return address;
}

CORE_FORCE_INLINE uint16_t am_abi_r(M6502 *c, uint8_t index)
{
    return index_read(c, am_abs(c), index);
}

CORE_FORCE_INLINE uint16_t am_abi_w(M6502 *c, uint8_t index)
{
    return index_write(c, am_abs(c), index);
}

CORE_FORCE_INLINE uint16_t am_izx(M6502 *c)
{
    uint8_t pointer = fetch(c);
    uint16_t lo;
    rd(c, pointer);
    pointer = (uint8_t)(pointer + X);
    lo = rd(c, pointer);
    return (uint16_t)(lo | (rd(c, (uint8_t)(pointer + 1u)) << 8));
}

/* (zp),Y's base: the pointer read from page zero. */
CORE_FORCE_INLINE uint16_t izy_base(M6502 *c)
{
    uint8_t pointer = fetch(c);
    uint16_t lo = rd(c, pointer);
    return (uint16_t)(lo | (rd(c, (uint8_t)(pointer + 1u)) << 8));
}

CORE_FORCE_INLINE uint16_t am_izy_r(M6502 *c)
{
    return index_read(c, izy_base(c), Y);
}

CORE_FORCE_INLINE uint16_t am_izy_w(M6502 *c)
{
    return index_write(c, izy_base(c), Y);
}

/* ---- Operations ------------------------------------------------------------------- */

CORE_FORCE_INLINE void set_nz(M6502 *c, uint8_t v)
{
    P = (uint8_t)((P & ~(FN | FZ)) | (v & FN) | (v ? 0u : FZ));
}

CORE_FORCE_INLINE void op_ora(M6502 *c, uint8_t v)
{
    A |= v;
    set_nz(c, A);
}

CORE_FORCE_INLINE void op_and(M6502 *c, uint8_t v)
{
    A &= v;
    set_nz(c, A);
}

CORE_FORCE_INLINE void op_eor(M6502 *c, uint8_t v)
{
    A ^= v;
    set_nz(c, A);
}

/* The binary sum's flags and result. */
CORE_FORCE_INLINE void add_binary(M6502 *c, uint8_t v)
{
    unsigned sum = (unsigned)A + v + (P & FC);
    P = (uint8_t)((P & ~(FC | FV)) | (sum > 0xFFu ? FC : 0u) |
                  ((~(A ^ v) & (A ^ sum) & 0x80u) ? FV : 0u));
    A = (uint8_t)sum;
    set_nz(c, A);
}

/* The NMOS 6502's decimal ADC (Bruce Clark, "Decimal Mode", appendix A):
 * Z from the binary sum, N and V from the sum before its high digit is
 * adjusted. */
static CORE_NOINLINE void add_decimal(M6502 *c, uint8_t v)
{
    unsigned carry = P & FC;
    unsigned binary = (A + v + carry) & 0xFFu;
    int lo = (A & 0x0F) + (v & 0x0F) + (int)carry;
    int sum, sum_signed;
    if (lo >= 0x0A) {
        lo = ((lo + 0x06) & 0x0F) + 0x10;
    }
    sum = (A & 0xF0) + (v & 0xF0) + lo;
    sum_signed = (int8_t)(A & 0xF0) + (int8_t)(v & 0xF0) + lo;
    P = (uint8_t)(P & ~(FN | FV | FZ | FC));
    P |= (uint8_t)((sum & 0x80) | (binary == 0 ? FZ : 0u) |
                   (sum_signed < -128 || sum_signed > 127 ? FV : 0u));
    if (sum >= 0xA0) {
        sum += 0x60;
    }
    if (sum >= 0x100) {
        P |= FC;
    }
    A = (uint8_t)sum;
}

/* The NMOS 6502's decimal SBC: the flags are the binary subtraction's. */
static CORE_NOINLINE void sub_decimal(M6502 *c, uint8_t v)
{
    uint8_t a = A;
    int borrow = (P & FC) ? 0 : 1;
    int lo = (a & 0x0F) - (v & 0x0F) - borrow;
    int r;
    add_binary(c, (uint8_t)~v);
    if (lo < 0) {
        lo = ((lo - 0x06) & 0x0F) - 0x10;
    }
    r = (a & 0xF0) - (v & 0xF0) + lo;
    if (r < 0) {
        r -= 0x60;
    }
    A = (uint8_t)r;
}

CORE_FORCE_INLINE bool decimal(const M6502 *c)
{
    return (P & FD) && c->variant->decimal;
}

CORE_FORCE_INLINE void op_adc(M6502 *c, uint8_t v)
{
    if (CORE_UNLIKELY(decimal(c))) {
        add_decimal(c, v);
    } else {
        add_binary(c, v);
    }
}

CORE_FORCE_INLINE void op_sbc(M6502 *c, uint8_t v)
{
    if (CORE_UNLIKELY(decimal(c))) {
        sub_decimal(c, v);
    } else {
        add_binary(c, (uint8_t)~v);
    }
}

CORE_FORCE_INLINE void compare(M6502 *c, uint8_t reg, uint8_t v)
{
    uint8_t r = (uint8_t)(reg - v);
    P = (uint8_t)((P & ~FC) | (reg >= v ? FC : 0u));
    set_nz(c, r);
}

CORE_FORCE_INLINE void op_cmp(M6502 *c, uint8_t v)
{
    compare(c, A, v);
}

CORE_FORCE_INLINE void op_bit(M6502 *c, uint8_t v)
{
    P = (uint8_t)((P & ~(FN | FV | FZ)) | (v & (FN | FV)) | ((A & v) ? 0u : FZ));
}

CORE_FORCE_INLINE void set_c(M6502 *c, unsigned carry)
{
    P = (uint8_t)((P & ~FC) | (carry ? FC : 0u));
}

CORE_FORCE_INLINE uint8_t op_asl(M6502 *c, uint8_t v)
{
    set_c(c, v & 0x80u);
    v = (uint8_t)(v << 1);
    set_nz(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_lsr(M6502 *c, uint8_t v)
{
    set_c(c, v & 0x01u);
    v = (uint8_t)(v >> 1);
    set_nz(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_rol(M6502 *c, uint8_t v)
{
    unsigned carry = P & FC;
    set_c(c, v & 0x80u);
    v = (uint8_t)((v << 1) | carry);
    set_nz(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_ror(M6502 *c, uint8_t v)
{
    unsigned carry = P & FC;
    set_c(c, v & 0x01u);
    v = (uint8_t)((v >> 1) | (carry << 7));
    set_nz(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_inc(M6502 *c, uint8_t v)
{
    v++;
    set_nz(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_dec(M6502 *c, uint8_t v)
{
    v--;
    set_nz(c, v);
    return v;
}

/* The undocumented read-modify-writes: a shift or a step, then an ALU operation. */
CORE_FORCE_INLINE uint8_t op_slo(M6502 *c, uint8_t v)
{
    v = op_asl(c, v);
    op_ora(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_rla(M6502 *c, uint8_t v)
{
    v = op_rol(c, v);
    op_and(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_sre(M6502 *c, uint8_t v)
{
    v = op_lsr(c, v);
    op_eor(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_rra(M6502 *c, uint8_t v)
{
    v = op_ror(c, v);
    op_adc(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_dcp(M6502 *c, uint8_t v)
{
    v--;
    op_cmp(c, v);
    return v;
}

CORE_FORCE_INLINE uint8_t op_isc(M6502 *c, uint8_t v)
{
    v++;
    op_sbc(c, v);
    return v;
}

/* The undocumented immediates. */
CORE_FORCE_INLINE void op_anc(M6502 *c, uint8_t v)
{
    op_and(c, v);
    set_c(c, A & 0x80u);
}

CORE_FORCE_INLINE void op_alr(M6502 *c, uint8_t v)
{
    A = op_lsr(c, (uint8_t)(A & v));
}

/* ARR: AND, then ROR with its own flags; on the NMOS 6502 in decimal mode
 * each digit is then adjusted ("No More Secrets", 6502 undocumented
 * opcodes). */
static void op_arr(M6502 *c, uint8_t v)
{
    uint8_t t = (uint8_t)(A & v);
    unsigned carry = P & FC;
    A = (uint8_t)((t >> 1) | (carry << 7));
    if (CORE_UNLIKELY(decimal(c))) {
        unsigned hi = t >> 4, lo = t & 0x0Fu;
        P = (uint8_t)((P & ~(FN | FV | FZ | FC)) | (carry ? FN : 0u) | (A ? 0u : FZ) |
                      (((t ^ A) & 0x40u) ? FV : 0u));
        if (lo + (lo & 1u) > 5u) {
            A = (uint8_t)((A & 0xF0u) | ((A + 6u) & 0x0Fu));
        }
        if (hi + (hi & 1u) > 5u) {
            P |= FC;
            A = (uint8_t)(A + 0x60u);
        }
        return;
    }
    set_nz(c, A);
    P = (uint8_t)((P & ~(FC | FV)) | ((A & 0x40u) ? FC : 0u) |
                  (((A >> 6) ^ (A >> 5)) & 1u ? FV : 0u));
}

CORE_FORCE_INLINE void op_ane(M6502 *c, uint8_t v)
{
    A = (uint8_t)((A | MAGIC) & X & v);
    set_nz(c, A);
}

CORE_FORCE_INLINE void op_lxa(M6502 *c, uint8_t v)
{
    A = X = (uint8_t)((A | c->variant->lxa) & v);
    set_nz(c, A);
}

CORE_FORCE_INLINE void op_sbx(M6502 *c, uint8_t v)
{
    uint8_t t = (uint8_t)(A & X);
    set_c(c, t >= v);
    X = (uint8_t)(t - v);
    set_nz(c, X);
}

CORE_FORCE_INLINE void op_lax(M6502 *c, uint8_t v)
{
    A = X = v;
    set_nz(c, v);
}

CORE_FORCE_INLINE void op_las(M6502 *c, uint8_t v)
{
    A = X = S = (uint8_t)(v & S);
    set_nz(c, A);
}

CORE_FORCE_INLINE void op_lda(M6502 *c, uint8_t v)
{
    A = v;
    set_nz(c, v);
}

CORE_FORCE_INLINE void op_ldx(M6502 *c, uint8_t v)
{
    X = v;
    set_nz(c, v);
}

CORE_FORCE_INLINE void op_ldy(M6502 *c, uint8_t v)
{
    Y = v;
    set_nz(c, v);
}

CORE_FORCE_INLINE void op_cpx(M6502 *c, uint8_t v)
{
    compare(c, X, v);
}

CORE_FORCE_INLINE void op_cpy(M6502 *c, uint8_t v)
{
    compare(c, Y, v);
}

CORE_FORCE_INLINE void op_nop(M6502 *c, uint8_t v)
{
    CORE_UNUSED(c);
    CORE_UNUSED(v);
}

/* SHA, SHX, SHY, TAS: `value` ANDed with the base's high byte plus one,
 * unless RDY halted the CPU in the cycle before the write (AccuracyCoin);
 * when the index crosses a page, that value is the address's high byte
 * too. The unfixed address is always read first. */
static void op_sh(M6502 *c, uint16_t base, uint8_t index, uint8_t value)
{
    uint16_t address = (uint16_t)(base + index);
    bool halted = c->t >= c->halt_at;
    rd(c, unfixed(base, address));
    if (!halted) {
        value = (uint8_t)(value & ((base >> 8) + 1u));
    }
    if ((base ^ address) & 0xFF00u) {
        address = (uint16_t)((value << 8) | (address & 0xFFu));
    }
    wr(c, address, value);
}

/* ---- Control flow ------------------------------------------------------------------ */

static void branch(M6502 *c, bool taken, unsigned *tweak)
{
    int8_t offset = (int8_t)fetch(c);
    uint16_t target;
    if (!taken) {
        return;
    }
    idle(c);
    target = (uint16_t)(PC + offset);
    if ((target ^ PC) & 0xFF00u) {
        rd(c, unfixed(PC, target));
    } else {
        *tweak |= TWEAK_EARLY;
    }
    PC = target;
}

static void update_int_at(M6502 *c)
{
    c->int_at = c->nmi_at < c->irq_at ? c->nmi_at : c->irq_at;
    c->int_at = c->so_at < c->int_at ? c->so_at : c->int_at;
}

/* SO's fall seen by a cycle after it: V set. */
static CORE_NOINLINE void overflow_seen(M6502 *c)
{
    P |= FV;
    c->so_at = M6502_NEVER;
    update_int_at(c);
}

/* V as a branch tests it in its operand's cycle (`t`). */
CORE_FORCE_INLINE uint8_t flag_v(M6502 *c)
{
    if (CORE_UNLIKELY(c->so_at < c->t)) {
        overflow_seen(c);
    }
    return P & FV;
}

static void take_nmi(M6502 *c)
{
    c->nmi_at = M6502_NEVER;
    update_int_at(c);
}

/* An interrupt sequence's last five cycles: PC and P pushed (B as given),
 * I set, the vector read. An NMI that came by the fourth cycle takes over
 * a BRK's or an IRQ's sequence; one that comes on the fifth (P's push) is lost on a
 * variant that blocks it. */
static void sequence(M6502 *c, uint16_t vector, uint8_t b)
{
    uint16_t lo;
    push(c, (uint8_t)(PC >> 8));
    push(c, (uint8_t)PC);
    if (vector != M6502_VECTOR_NMI && c->bus.catch_up != NULL) {
        c->bus.catch_up(c->bus.user, c);
    }
    if (vector != M6502_VECTOR_NMI && c->nmi_at <= c->t - 1u) {
        vector = M6502_VECTOR_NMI;
        take_nmi(c);
    } else if (vector != M6502_VECTOR_NMI && c->nmi_at == c->t && c->variant->blocks_nmi) {
        take_nmi(c);
    }
    push(c, (uint8_t)(P | FU | b));
    P |= FI;
    lo = rd(c, vector);
    PC = (uint16_t)(lo | (rd(c, (uint16_t)(vector + 1u)) << 8));
    c->interrupts++;
    if (c->bus.interrupt != NULL) {
        c->bus.interrupt(c->bus.user, c, vector);
    }
}

static void take_interrupt(M6502 *c)
{
    uint16_t vector = M6502_VECTOR_IRQ;
    idle(c);
    idle(c);
    if (c->nmi_at <= c->poll) {
        vector = M6502_VECTOR_NMI;
        take_nmi(c);
    }
    sequence(c, vector, 0);
    c->polled = false;
}

/* The reset sequence: the interrupt's cycles with the stack read, not written. */
static void run_reset(M6502 *c)
{
    uint16_t lo;
    c->reset_pending = false;
    c->jammed = false;
    idle(c);
    idle(c);
    rd(c, (uint16_t)(STACK | S--));
    rd(c, (uint16_t)(STACK | S--));
    rd(c, (uint16_t)(STACK | S--));
    P |= FI;
    lo = rd(c, M6502_VECTOR_RESET);
    PC = (uint16_t)(lo | (rd(c, M6502_VECTOR_RESET + 1u) << 8));
    c->polled = false;
}

/* JAM: two more reads of the vector's bytes, then FFFFh until a reset. */
static void jam(M6502 *c)
{
    idle(c);
    rd(c, 0xFFFFu);
    rd(c, 0xFFFEu);
    rd(c, 0xFFFEu);
    c->jammed = true;
}

static void run_jammed(M6502 *c)
{
    const uint8_t *page = c->read[0xFFFFu >> M6502_PAGE_SHIFT];
    if (page != NULL && c->halt_at == M6502_NEVER) {
        c->data = page[0xFFFFu & M6502_PAGE_MASK];
        c->t = c->limit;
        return;
    }
    rd(c, 0xFFFFu);
}

/* ---- The opcodes ------------------------------------------------------------------- */

/* An operation reading its operand, in the eight modes of the ALU group. */
#define ALU_CASES(base, op)                                              \
    case (base) + 0x01: op(c, rd(c, am_izx(c))); break;                  \
    case (base) + 0x05: op(c, rd(c, am_zp(c))); break;                   \
    case (base) + 0x09: op(c, rd(c, am_imm(c))); break;                  \
    case (base) + 0x0D: op(c, rd(c, am_abs(c))); break;                  \
    case (base) + 0x11: op(c, rd(c, am_izy_r(c))); break;                \
    case (base) + 0x15: op(c, rd(c, am_zpi(c, X))); break;               \
    case (base) + 0x19: op(c, rd(c, am_abi_r(c, Y))); break;             \
    case (base) + 0x1D: op(c, rd(c, am_abi_r(c, X))); break;

/* Read, the old value written back, the new one written. */
#define RMW(address, op)                                                 \
    do {                                                                 \
        uint16_t ea_ = (address);                                        \
        uint8_t v_ = rd(c, ea_);                                         \
        wr(c, ea_, v_);                                                  \
        wr(c, ea_, op(c, v_));                                           \
    } while (0)

/* A documented read-modify-write: zp, abs, zp,X, abs,X and A. */
#define RMW_CASES(base, op)                                              \
    case (base) + 0x06: RMW(am_zp(c), op); break;                        \
    case (base) + 0x0E: RMW(am_abs(c), op); break;                       \
    case (base) + 0x16: RMW(am_zpi(c, X), op); break;                    \
    case (base) + 0x1E: RMW(am_abi_w(c, X), op); break;

#define ACC_CASE(opcode, op)                                             \
    case (opcode): idle(c); A = op(c, A); break;

/* An undocumented read-modify-write: the ALU group's modes but immediate. */
#define URMW_CASES(base, op)                                             \
    case (base) + 0x03: RMW(am_izx(c), op); break;                       \
    case (base) + 0x07: RMW(am_zp(c), op); break;                        \
    case (base) + 0x0F: RMW(am_abs(c), op); break;                       \
    case (base) + 0x13: RMW(am_izy_w(c), op); break;                     \
    case (base) + 0x17: RMW(am_zpi(c, X), op); break;                    \
    case (base) + 0x1B: RMW(am_abi_w(c, Y), op); break;                  \
    case (base) + 0x1F: RMW(am_abi_w(c, X), op); break;

#define READ_CASE(opcode, address, op)                                   \
    case (opcode): op(c, rd(c, address)); break;

#define WRITE_CASE(opcode, address, value)                               \
    case (opcode): { uint16_t ea_ = (address); wr(c, ea_, (value)); break; }

#define IMPLIED_CASE(opcode, statement)                                  \
    case (opcode): idle(c); statement; break;

#define BRANCH_CASE(opcode, condition)                                   \
    case (opcode): branch(c, (condition), &tweak); break;

/* Runs the instruction whose opcode was fetched; returns its TWEAK_* bits. */
static unsigned execute(M6502 *c, uint8_t op)
{
    unsigned tweak = 0;
    switch (op) {
    ALU_CASES(0x00, op_ora)
    ALU_CASES(0x20, op_and)
    ALU_CASES(0x40, op_eor)
    ALU_CASES(0x60, op_adc)
    ALU_CASES(0xA0, op_lda)
    ALU_CASES(0xC0, op_cmp)
    ALU_CASES(0xE0, op_sbc)
    READ_CASE(0xEB, am_imm(c), op_sbc)

    RMW_CASES(0x00, op_asl)
    RMW_CASES(0x20, op_rol)
    RMW_CASES(0x40, op_lsr)
    RMW_CASES(0x60, op_ror)
    RMW_CASES(0xC0, op_dec)
    RMW_CASES(0xE0, op_inc)
    ACC_CASE(0x0A, op_asl)
    ACC_CASE(0x2A, op_rol)
    ACC_CASE(0x4A, op_lsr)
    ACC_CASE(0x6A, op_ror)

    URMW_CASES(0x00, op_slo)
    URMW_CASES(0x20, op_rla)
    URMW_CASES(0x40, op_sre)
    URMW_CASES(0x60, op_rra)
    URMW_CASES(0xC0, op_dcp)
    URMW_CASES(0xE0, op_isc)

    /* STA: the ALU group's modes, the indexed ones always fixing the page. */
    WRITE_CASE(0x81, am_izx(c), A)
    WRITE_CASE(0x85, am_zp(c), A)
    WRITE_CASE(0x8D, am_abs(c), A)
    WRITE_CASE(0x91, am_izy_w(c), A)
    WRITE_CASE(0x95, am_zpi(c, X), A)
    WRITE_CASE(0x99, am_abi_w(c, Y), A)
    WRITE_CASE(0x9D, am_abi_w(c, X), A)
    WRITE_CASE(0x84, am_zp(c), Y)
    WRITE_CASE(0x8C, am_abs(c), Y)
    WRITE_CASE(0x94, am_zpi(c, X), Y)
    WRITE_CASE(0x86, am_zp(c), X)
    WRITE_CASE(0x8E, am_abs(c), X)
    WRITE_CASE(0x96, am_zpi(c, Y), X)
    WRITE_CASE(0x83, am_izx(c), (uint8_t)(A & X))
    WRITE_CASE(0x87, am_zp(c), (uint8_t)(A & X))
    WRITE_CASE(0x8F, am_abs(c), (uint8_t)(A & X))
    WRITE_CASE(0x97, am_zpi(c, Y), (uint8_t)(A & X))

    READ_CASE(0xA2, am_imm(c), op_ldx)
    READ_CASE(0xA6, am_zp(c), op_ldx)
    READ_CASE(0xAE, am_abs(c), op_ldx)
    READ_CASE(0xB6, am_zpi(c, Y), op_ldx)
    READ_CASE(0xBE, am_abi_r(c, Y), op_ldx)
    READ_CASE(0xA0, am_imm(c), op_ldy)
    READ_CASE(0xA4, am_zp(c), op_ldy)
    READ_CASE(0xAC, am_abs(c), op_ldy)
    READ_CASE(0xB4, am_zpi(c, X), op_ldy)
    READ_CASE(0xBC, am_abi_r(c, X), op_ldy)
    READ_CASE(0xA3, am_izx(c), op_lax)
    READ_CASE(0xA7, am_zp(c), op_lax)
    READ_CASE(0xAF, am_abs(c), op_lax)
    READ_CASE(0xB3, am_izy_r(c), op_lax)
    READ_CASE(0xB7, am_zpi(c, Y), op_lax)
    READ_CASE(0xBF, am_abi_r(c, Y), op_lax)
    READ_CASE(0xBB, am_abi_r(c, Y), op_las)
    READ_CASE(0xE0, am_imm(c), op_cpx)
    READ_CASE(0xE4, am_zp(c), op_cpx)
    READ_CASE(0xEC, am_abs(c), op_cpx)
    READ_CASE(0xC0, am_imm(c), op_cpy)
    READ_CASE(0xC4, am_zp(c), op_cpy)
    READ_CASE(0xCC, am_abs(c), op_cpy)
    READ_CASE(0x24, am_zp(c), op_bit)
    READ_CASE(0x2C, am_abs(c), op_bit)
    READ_CASE(0x0B, am_imm(c), op_anc)
    READ_CASE(0x2B, am_imm(c), op_anc)
    READ_CASE(0x4B, am_imm(c), op_alr)
    READ_CASE(0x6B, am_imm(c), op_arr)
    READ_CASE(0x8B, am_imm(c), op_ane)
    READ_CASE(0xAB, am_imm(c), op_lxa)
    READ_CASE(0xCB, am_imm(c), op_sbx)

    /* The NOPs that read: immediate, zp, zp,X, abs, abs,X. */
    READ_CASE(0x80, am_imm(c), op_nop)
    READ_CASE(0x82, am_imm(c), op_nop)
    READ_CASE(0x89, am_imm(c), op_nop)
    READ_CASE(0xC2, am_imm(c), op_nop)
    READ_CASE(0xE2, am_imm(c), op_nop)
    READ_CASE(0x04, am_zp(c), op_nop)
    READ_CASE(0x44, am_zp(c), op_nop)
    READ_CASE(0x64, am_zp(c), op_nop)
    READ_CASE(0x0C, am_abs(c), op_nop)
    READ_CASE(0x14, am_zpi(c, X), op_nop)
    READ_CASE(0x34, am_zpi(c, X), op_nop)
    READ_CASE(0x54, am_zpi(c, X), op_nop)
    READ_CASE(0x74, am_zpi(c, X), op_nop)
    READ_CASE(0xD4, am_zpi(c, X), op_nop)
    READ_CASE(0xF4, am_zpi(c, X), op_nop)
    READ_CASE(0x1C, am_abi_r(c, X), op_nop)
    READ_CASE(0x3C, am_abi_r(c, X), op_nop)
    READ_CASE(0x5C, am_abi_r(c, X), op_nop)
    READ_CASE(0x7C, am_abi_r(c, X), op_nop)
    READ_CASE(0xDC, am_abi_r(c, X), op_nop)
    READ_CASE(0xFC, am_abi_r(c, X), op_nop)

    case 0x93: op_sh(c, izy_base(c), Y, (uint8_t)(A & X)); break;   /* SHA (zp),Y */
    case 0x9F: op_sh(c, am_abs(c), Y, (uint8_t)(A & X)); break;     /* SHA abs,Y */
    case 0x9E: op_sh(c, am_abs(c), Y, X); break;                    /* SHX abs,Y */
    case 0x9C: op_sh(c, am_abs(c), X, Y); break;                    /* SHY abs,X */
    case 0x9B: {                                                    /* TAS abs,Y */
        uint16_t base = am_abs(c);
        S = (uint8_t)(A & X);
        op_sh(c, base, Y, S);
        break;
    }

    IMPLIED_CASE(0xEA, (void)0)
    IMPLIED_CASE(0x1A, (void)0)
    IMPLIED_CASE(0x3A, (void)0)
    IMPLIED_CASE(0x5A, (void)0)
    IMPLIED_CASE(0x7A, (void)0)
    IMPLIED_CASE(0xDA, (void)0)
    IMPLIED_CASE(0xFA, (void)0)
    IMPLIED_CASE(0xAA, op_ldx(c, A))
    IMPLIED_CASE(0xA8, op_ldy(c, A))
    IMPLIED_CASE(0x8A, op_lda(c, X))
    IMPLIED_CASE(0x98, op_lda(c, Y))
    IMPLIED_CASE(0xBA, op_ldx(c, S))
    IMPLIED_CASE(0x9A, S = X)
    IMPLIED_CASE(0xE8, op_ldx(c, (uint8_t)(X + 1u)))
    IMPLIED_CASE(0xCA, op_ldx(c, (uint8_t)(X - 1u)))
    IMPLIED_CASE(0xC8, op_ldy(c, (uint8_t)(Y + 1u)))
    IMPLIED_CASE(0x88, op_ldy(c, (uint8_t)(Y - 1u)))
    IMPLIED_CASE(0x18, P &= (uint8_t)~FC)
    IMPLIED_CASE(0x38, P |= FC)
    IMPLIED_CASE(0xD8, P &= (uint8_t)~FD)
    IMPLIED_CASE(0xF8, P |= FD)
    IMPLIED_CASE(0xB8, P &= (uint8_t)~FV)
    IMPLIED_CASE(0x58, (P &= (uint8_t)~FI, tweak = TWEAK_I_LATE))
    IMPLIED_CASE(0x78, (P |= FI, tweak = TWEAK_I_LATE))

    BRANCH_CASE(0x10, !(P & FN))
    BRANCH_CASE(0x30, (P & FN) != 0)
    BRANCH_CASE(0x50, !flag_v(c))
    BRANCH_CASE(0x70, flag_v(c) != 0)
    BRANCH_CASE(0x90, !(P & FC))
    BRANCH_CASE(0xB0, (P & FC) != 0)
    BRANCH_CASE(0xD0, !(P & FZ))
    BRANCH_CASE(0xF0, (P & FZ) != 0)

    case 0x48: idle(c); push(c, A); break;                                  /* PHA */
    case 0x08: idle(c); push(c, (uint8_t)(P | FB | FU)); break;             /* PHP */
    case 0x68: idle(c); rd(c, (uint16_t)(STACK | S)); op_lda(c, pull(c)); break;   /* PLA */
    case 0x28:                                                              /* PLP */
        idle(c);
        rd(c, (uint16_t)(STACK | S));
        P = (uint8_t)((pull(c) & ~FB) | FU);
        tweak = TWEAK_I_LATE;
        break;
    case 0x4C: PC = am_abs(c); break;                                       /* JMP abs */
    case 0x6C: {                                                            /* JMP (abs) */
        uint16_t pointer = am_abs(c);
        uint16_t lo = rd(c, pointer);
        PC = (uint16_t)(lo | (rd(c, unfixed(pointer, (uint16_t)(pointer + 1u))) << 8));
        break;
    }
    case 0x20: {                                                            /* JSR */
        uint16_t lo = fetch(c);
        rd(c, (uint16_t)(STACK | S));
        push(c, (uint8_t)(PC >> 8));
        push(c, (uint8_t)PC);
        PC = (uint16_t)(lo | (rd(c, PC) << 8));
        break;
    }
    case 0x60: {                                                            /* RTS */
        uint16_t lo;
        idle(c);
        rd(c, (uint16_t)(STACK | S));
        lo = pull(c);
        PC = (uint16_t)(lo | (pull(c) << 8));
        idle(c);
        PC++;
        break;
    }
    case 0x40: {                                                            /* RTI */
        uint16_t lo;
        idle(c);
        rd(c, (uint16_t)(STACK | S));
        P = (uint8_t)((pull(c) & ~FB) | FU);
        lo = pull(c);
        PC = (uint16_t)(lo | (pull(c) << 8));
        break;
    }
    case 0x00:                                                              /* BRK */
        fetch(c);
        sequence(c, M6502_VECTOR_IRQ, FB);
        tweak = TWEAK_NONE;
        break;

    case 0x02: case 0x12: case 0x22: case 0x32: case 0x42: case 0x52:
    case 0x62: case 0x72: case 0x92: case 0xB2: case 0xD2: case 0xF2:
        jam(c);
        tweak = TWEAK_NONE;
        break;

    default:
        CORE_ASSERT(!"every opcode has a case");
        break;
    }
    return tweak;
}

/* ---- The run loop ------------------------------------------------------------------- */

/* The earliest IRQ window: the earliest source's, joined with those that overlap it. */
static void update_irq(M6502 *c)
{
    uint32_t at = M6502_NEVER, end = M6502_NEVER;
    unsigned i;
    bool grew = true;
    for (i = 0; i < M6502_IRQ_SOURCES; i++) {
        if (c->irq_source[i] < at) {
            at = c->irq_source[i];
            end = c->irq_until[i];
        }
    }
    while (grew) {
        grew = false;
        for (i = 0; i < M6502_IRQ_SOURCES; i++) {
            if (c->irq_source[i] <= end && c->irq_until[i] > end) {
                end = c->irq_until[i];
                grew = true;
            }
        }
    }
    c->irq_at = at;
    c->irq_end = end;
    update_int_at(c);
}

/* An interrupt line low by the last poll: NMI's edge, or /IRQ in a window (those that ended
 * before it dropped) with I clear. */
static CORE_NOINLINE bool interrupt_polled(M6502 *c)
{
    unsigned i;
    if (c->so_at <= c->poll) {
        overflow_seen(c);
    }
    if (c->nmi_at <= c->poll) {
        return true;
    }
    if (c->irq_end <= c->poll) {
        for (i = 0; i < M6502_IRQ_SOURCES; i++) {
            if (c->irq_until[i] <= c->poll) {
                c->irq_source[i] = M6502_NEVER;
                c->irq_until[i] = M6502_NEVER;
            }
        }
        update_irq(c);
    }
    return !c->poll_i && c->irq_at <= c->poll && c->poll < c->irq_end;
}

/* Before an instruction: true if an interrupt polled by the last one is taken. */
CORE_FORCE_INLINE bool interrupt_due(M6502 *c)
{
    return c->polled && c->int_at <= c->poll && interrupt_polled(c);
}

/* After an instruction that began at `start` with flags `p_before`. */
CORE_FORCE_INLINE void set_poll(M6502 *c, unsigned tweak, uint8_t p_before)
{
    if (CORE_LIKELY(tweak == 0)) {
        c->poll = c->t - 2u;
        c->poll_i = (P & FI) != 0;
        c->polled = true;
        return;
    }
    c->poll = c->t - ((tweak & TWEAK_EARLY) ? 3u : 2u);
    c->poll_i = (((tweak & TWEAK_I_LATE) ? p_before : P) & FI) != 0;
    c->polled = !(tweak & TWEAK_NONE);
}

/* At a marked address: true to run the instruction, false if the run
 * stops (then `*stopped`) or PC moved (look again). */
static bool check_mark(M6502 *c, bool *stopped)
{
    uint16_t pc = PC;
    if (c->bus.mark == NULL || c->bus.mark(c->bus.user, c) == M6502_MARK_STOP) {
        *stopped = true;
        return false;
    }
    return PC == pc;
}

M6502Stop m6502_run(M6502 *c, uint32_t limit)
{
    bool skip = c->skip_mark;
    c->skip_mark = false;
    c->stop_requested = false;
    c->limit = limit;
    while (c->t < c->limit) {
        uint8_t p_before;
        if (CORE_UNLIKELY(c->reset_pending)) {
            run_reset(c);
            continue;
        }
        if (CORE_UNLIKELY(c->jammed)) {
            run_jammed(c);
            continue;
        }
        if (CORE_UNLIKELY(interrupt_due(c))) {
            take_interrupt(c);
            skip = false;
            continue;
        }
        if (CORE_UNLIKELY(c->mark_count != 0) && !skip &&
            (c->marks[PC >> 3] >> (PC & 7u)) & 1u) {
            bool stopped = false;
            if (!check_mark(c, &stopped)) {
                if (stopped) {
                    return M6502_STOP_MARK;
                }
                continue;
            }
        }
        skip = false;
        p_before = P;
        set_poll(c, execute(c, fetch(c)), p_before);
    }
    return c->stop_requested ? M6502_STOP_REQUEST : M6502_STOP_LIMIT;
}

/* ---- API ---------------------------------------------------------------------------- */

void m6502_init(M6502 *c, const M6502Variant *variant, const M6502Bus *bus)
{
    unsigned i;
    memset(c, 0, sizeof *c);
    c->variant = variant;
    c->bus = *bus;
    c->r.p = FU;
    c->halt_at = M6502_NEVER;
    c->nmi_at = M6502_NEVER;
    c->irq_at = M6502_NEVER;
    c->irq_end = M6502_NEVER;
    c->int_at = M6502_NEVER;
    c->so_at = M6502_NEVER;
    for (i = 0; i < M6502_IRQ_SOURCES; i++) {
        c->irq_source[i] = M6502_NEVER;
        c->irq_until[i] = M6502_NEVER;
    }
    c->reset_pending = true;
}

void m6502_reset(M6502 *c)
{
    c->reset_pending = true;
}

void m6502_map(M6502 *c, unsigned page, const uint8_t *read, uint8_t *write)
{
    CORE_ASSERT(page < M6502_PAGE_COUNT);
    CORE_ASSERT(read != NULL || c->bus.read != NULL);
    CORE_ASSERT(write != NULL || c->bus.write != NULL);
    c->read[page] = read;
    c->write[page] = write;
}

void m6502_request_stop(M6502 *c)
{
    c->stop_requested = true;
    c->limit = 0;
}

void m6502_set_overflow(M6502 *c, uint32_t at)
{
    if (c->so_at <= c->t) {                 /* come by now: never lost */
        P |= FV;
    }
    c->so_at = at;
    update_int_at(c);
}

void m6502_nmi(M6502 *c, uint32_t at)
{
    if (at < c->nmi_at) {
        c->nmi_at = at;
        update_int_at(c);
    }
}

void m6502_cancel_nmi(M6502 *c)
{
    c->nmi_at = M6502_NEVER;
    update_int_at(c);
}

void m6502_set_irq_window(M6502 *c, unsigned source, uint32_t at, uint32_t until)
{
    CORE_ASSERT(source < M6502_IRQ_SOURCES);
    if (at >= until) {
        at = until = M6502_NEVER;
    }
    if (c->irq_source[source] == at && c->irq_until[source] == until) {
        return;
    }
    c->irq_source[source] = at;
    c->irq_until[source] = until;
    update_irq(c);
}

void m6502_set_irq(M6502 *c, unsigned source, uint32_t at)
{
    m6502_set_irq_window(c, source, at, M6502_NEVER);
}

static uint32_t rebased(uint32_t time, uint32_t cycles)
{
    if (time == M6502_NEVER) {
        return time;
    }
    return time > cycles ? time - cycles : 0;
}

void m6502_rebase(M6502 *c, uint32_t cycles)
{
    unsigned i;
    c->t -= cycles;
    c->limit = rebased(c->limit, cycles);
    c->halt_at = rebased(c->halt_at, cycles);
    c->nmi_at = rebased(c->nmi_at, cycles);
    c->irq_at = rebased(c->irq_at, cycles);
    c->irq_end = rebased(c->irq_end, cycles);
    c->int_at = rebased(c->int_at, cycles);
    c->so_at = rebased(c->so_at, cycles);
    c->poll = rebased(c->poll, cycles);
    for (i = 0; i < M6502_IRQ_SOURCES; i++) {
        c->irq_source[i] = rebased(c->irq_source[i], cycles);
        c->irq_until[i] = rebased(c->irq_until[i], cycles);
    }
}

void m6502_set_mark(M6502 *c, uint16_t address, bool marked)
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

void m6502_clear_marks(M6502 *c)
{
    memset(c->marks, 0, sizeof c->marks);
    c->mark_count = 0;
}

bool m6502_is_marked(const M6502 *c, uint16_t address)
{
    return (c->marks[address >> 3] >> (address & 7u)) & 1u;
}

void m6502_skip_mark(M6502 *c)
{
    c->skip_mark = true;
}
