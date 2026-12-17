/*
 * emu/w65816/w65816.c - The 65816 interpreter (see w65816.h).
 *
 * The instructions are written once (w65816_exec.h) and compiled once per
 * mode: emulation, and native with each of M and X at 8 or 16 bits. The
 * run loop picks the mode's function from E, M and X before each
 * instruction, so no instruction tests a width or the emulation mode.
 *
 * Interrupts are polled as an instruction's last cycle starts (`last`),
 * with I as it is then: an instruction that changes I polls with the old
 * value, RTI with the pulled one. An implied instruction's last cycle is
 * a read of PC instead of an internal cycle when an interrupt is due then
 * (it lasts an access, not an internal cycle).
 */
#include "emu/w65816/w65816.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

#define A   c->r.a
#define X   c->r.x
#define Y   c->r.y
#define S   c->r.s
#define D   c->r.d
#define P   c->r.p
#define PC  c->r.pc
#define DBR c->r.dbr
#define PBR c->r.pbr

#define FC W65816_FLAG_C
#define FZ W65816_FLAG_Z
#define FI W65816_FLAG_I
#define FD W65816_FLAG_D
#define FX W65816_FLAG_X
#define FM W65816_FLAG_M
#define FV W65816_FLAG_V
#define FN W65816_FLAG_N

#define BANK 0xFFFFFFu   /* a 24-bit address's next byte: carries into the bank */
#define ZERO 0x00FFFFu   /* bank 0's (the direct page, the stack): wraps in it */

#define PB ((uint32_t)PBR << 16)
#define DB ((uint32_t)DBR << 16)

/* ---- Bus ------------------------------------------------------------------------ */

static CORE_NOINLINE void halt(W65816 *c, unsigned length)
{
    c->bus.halt(c->bus.user, c, length);
}

CORE_FORCE_INLINE uint8_t rd(W65816 *c, uint32_t address)
{
    unsigned page = address >> W65816_PAGE_SHIFT;
    const uint8_t *base;
    uint8_t v;
    if (CORE_UNLIKELY(c->t >= c->halt_at)) {
        halt(c, c->speed[page]);
    }
    base = c->read[page];
    if (CORE_LIKELY(base != NULL)) {
        v = base[address & W65816_PAGE_MASK];
    } else {
        v = c->bus.read(c->bus.user, c, address);
    }
    c->data = v;
    c->t += c->speed[page];
    c->cycles++;
    return v;
}

/* An interrupt sequence reaches its vector (a debugger's interrupt breakpoints). */
CORE_FORCE_INLINE void announce(W65816 *c, uint16_t vector)
{
    if (CORE_UNLIKELY(c->bus.interrupt != NULL)) {
        c->bus.interrupt(c->bus.user, c, vector);
    }
}

/* A hardware interrupt's or the reset's vector byte. */
static uint8_t rd_vector(W65816 *c, uint16_t address)
{
    uint8_t v = rd(c, address);
    return c->bus.vector != NULL ? c->bus.vector(c->bus.user, c, address, v) : v;
}

CORE_FORCE_INLINE void wr(W65816 *c, uint32_t address, uint8_t value)
{
    unsigned page = address >> W65816_PAGE_SHIFT;
    uint8_t *base;
    if (CORE_UNLIKELY(c->t >= c->halt_at)) {
        halt(c, c->speed[page]);
    }
    base = c->write[page];
    if (CORE_LIKELY(base != NULL)) {
        base[address & W65816_PAGE_MASK] = value;
    } else {
        c->bus.write(c->bus.user, c, address, value);
    }
    c->data = value;
    c->t += c->speed[page];
    c->cycles++;
}

/* An internal cycle: nothing on the bus. */
CORE_FORCE_INLINE void io(W65816 *c)
{
    if (CORE_UNLIKELY(c->t >= c->halt_at)) {
        halt(c, c->io_cycles);
    }
    c->t += c->io_cycles;
    c->cycles++;
}

CORE_FORCE_INLINE uint8_t fetch(W65816 *c)
{
    return rd(c, PB | PC++);
}

/* The stack as the new instructions use it: S's 16 bits, in emulation
 * mode too (the instruction puts S's high byte back to 01h after). */
CORE_FORCE_INLINE void pushn(W65816 *c, uint8_t value)
{
    wr(c, S, value);
    S--;
}

CORE_FORCE_INLINE uint8_t pulln(W65816 *c)
{
    S++;
    return rd(c, S);
}

/* ---- Interrupts ------------------------------------------------------------------ */

CORE_FORCE_INLINE void update_int_at(W65816 *c)
{
    c->int_at = c->nmi_at < c->irq_at ? c->nmi_at : c->irq_at;
}

/* The last cycle starts: the lines are polled, with I as it is. */
CORE_FORCE_INLINE void last(W65816 *c)
{
    c->poll = c->t;
    c->poll_i = (P & FI) != 0;
}

/* An interrupt polled by the last cycle is taken. */
CORE_FORCE_INLINE bool interrupt_due(const W65816 *c)
{
    return c->int_at <= c->poll &&
           (c->nmi_at <= c->poll || (!c->poll_i && c->irq_at <= c->poll));
}

/* An implied instruction's last cycle: a read of PC if an interrupt is due. */
CORE_FORCE_INLINE void io_last(W65816 *c)
{
    last(c);
    if (CORE_UNLIKELY(interrupt_due(c))) {
        rd(c, PB | PC);
    } else {
        io(c);
    }
}

/* ---- Operations ------------------------------------------------------------------ */

CORE_FORCE_INLINE void nz(W65816 *c, unsigned v, unsigned sign, unsigned mask)
{
    P = (uint8_t)((P & ~(FN | FZ)) | ((v & sign) ? FN : 0u) | ((v & mask) ? 0u : FZ));
}

/* P written whole (PLP, RTI, REP, SEP): M and X stay set in emulation
 * mode; X set clears the index registers' high bytes. */
CORE_FORCE_INLINE void set_p(W65816 *c, unsigned value)
{
    P = (uint8_t)value;
    if (c->r.e) {
        P |= FM | FX;
    }
    if (P & FX) {
        X &= 0xFFu;
        Y &= 0xFFu;
    }
}

/* Decimal ADC and SBC (SBC with `v` complemented), a digit at a time, the
 * last digit adjusted after V is taken from the unadjusted sum. */
static CORE_NOINLINE unsigned add_decimal(W65816 *c, unsigned a, unsigned v, unsigned bits,
                                          bool sub)
{
    int r = 0;
    unsigned carry = P & FC, shift;
    unsigned top = 1u << bits;
    for (shift = 0; shift < bits; shift += 4) {
        int digit_top = (int)(0x10u << shift) - 1;
        r = (int)(a & (0xFu << shift)) + (int)(v & (0xFu << shift)) + (int)(carry << shift) +
            (r & (int)((1u << shift) - 1u));
        if (shift + 4 == bits) {
            break;
        }
        if (sub) {
            if (r <= digit_top) {
                r -= (int)(6u << shift);
            }
        } else if (r > (int)(0xAu << shift) - 1) {
            r += (int)(6u << shift);
        }
        carry = r > digit_top;
    }
    P = (uint8_t)(P & ~FV);
    if (~(a ^ v) & (a ^ (unsigned)r) & (top >> 1)) {
        P |= FV;
    }
    if (sub) {
        if (r <= (int)top - 1) {
            r -= (int)(6u << shift);
        }
    } else if (r > (int)(0xAu << shift) - 1) {
        r += (int)(6u << shift);
    }
    P = (uint8_t)((P & ~FC) | (r > (int)top - 1 ? FC : 0u));
    nz(c, (unsigned)r, top >> 1, top - 1u);
    return (unsigned)r & (top - 1u);
}

/* ADC, and SBC with `v` complemented, at `bits` (8 or 16). */
CORE_FORCE_INLINE unsigned add(W65816 *c, unsigned a, unsigned v, unsigned bits, bool sub)
{
    unsigned top = 1u << bits, r;
    if (CORE_UNLIKELY(P & FD)) {
        return add_decimal(c, a, v, bits, sub);
    }
    r = a + v + (P & FC);
    P = (uint8_t)((P & ~(FC | FV)) | (r >= top ? FC : 0u) |
                  ((~(a ^ v) & (a ^ r) & (top >> 1)) ? FV : 0u));
    nz(c, r, top >> 1, top - 1u);
    return r & (top - 1u);
}

CORE_FORCE_INLINE void compare(W65816 *c, unsigned a, unsigned v, unsigned sign, unsigned mask)
{
    P = (uint8_t)((P & ~FC) | (a >= v ? FC : 0u));
    nz(c, a - v, sign, mask);
}

/* ---- The modes ------------------------------------------------------------------- */

#define W65816_CAT2(a, b) a##b
#define W65816_CAT(a, b)  W65816_CAT2(a, b)

#define W_E 1
#define W_M8 1
#define W_X8 1
#define W_SUFFIX _e
#include "emu/w65816/w65816_exec.h"
#undef W_E
#undef W_M8
#undef W_X8
#undef W_SUFFIX

#define W_E 0
#define W_M8 0
#define W_X8 0
#define W_SUFFIX _m16x16
#include "emu/w65816/w65816_exec.h"
#undef W_M8
#undef W_X8
#undef W_SUFFIX

#define W_M8 0
#define W_X8 1
#define W_SUFFIX _m16x8
#include "emu/w65816/w65816_exec.h"
#undef W_M8
#undef W_X8
#undef W_SUFFIX

#define W_M8 1
#define W_X8 0
#define W_SUFFIX _m8x16
#include "emu/w65816/w65816_exec.h"
#undef W_M8
#undef W_X8
#undef W_SUFFIX

#define W_M8 1
#define W_X8 1
#define W_SUFFIX _m8x8
#include "emu/w65816/w65816_exec.h"
#undef W_E
#undef W_M8
#undef W_X8
#undef W_SUFFIX

typedef void (*ExecuteFn)(W65816 *c, uint8_t op);
typedef void (*InterruptFn)(W65816 *c);

/* By mode(): emulation, then native by M and X (P's bits 5 and 4). */
static const ExecuteFn EXECUTE[5] = {
    execute_e, execute_m16x16, execute_m16x8, execute_m8x16, execute_m8x8
};
static const InterruptFn INTERRUPT[5] = {
    interrupt_e, interrupt_m16x16, interrupt_m16x8, interrupt_m8x16, interrupt_m8x8
};

CORE_FORCE_INLINE unsigned mode(const W65816 *c)
{
    return c->r.e ? 0u : 1u + ((P >> 4) & 3u);
}

/* ---- The run loop ----------------------------------------------------------------- */

/* The reset sequence: two internal cycles, three of the stack (S lowered
 * by 3, nothing written), the vector. */
static void run_reset(W65816 *c)
{
    uint16_t lo;
    c->reset_pending = false;
    c->stopped = false;
    c->waiting = false;
    io(c);
    io(c);
    io(c);
    io(c);
    io(c);
    c->r.e = true;
    S = (uint16_t)(0x0100u | ((S - 3u) & 0xFFu));
    D = 0;
    DBR = 0;
    PBR = 0;
    set_p(c, (P | FI) & ~FD);
    lo = rd_vector(c, W65816_VECTOR_RESET);
    last(c);
    PC = (uint16_t)(lo | (rd_vector(c, W65816_VECTOR_RESET + 1u) << 8));
}

/* WAI: internal cycles until NMI or /IRQ (with I set or not), then one more. */
static void run_waiting(W65816 *c)
{
    if (c->int_at > c->t) {
        uint32_t until = c->int_at < c->limit ? c->int_at : c->limit;
        if (c->halt_at < until) {
            until = c->halt_at;
        }
        if (until > c->t) {
            uint32_t steps = (until - c->t + c->io_cycles - 1u) / c->io_cycles;
            c->t += steps * c->io_cycles;
            c->cycles += steps;
        }
        if (c->t >= c->halt_at) {
            halt(c, c->io_cycles);
        }
        return;
    }
    c->waiting = false;
    last(c);
    io(c);
}

CORE_FORCE_INLINE bool marked(const W65816 *c, uint32_t address)
{
    const uint8_t *marks = c->marks[address >> W65816_PAGE_SHIFT];
    unsigned bit = address & W65816_PAGE_MASK;
    return marks != NULL && ((marks[bit >> 3] >> (bit & 7u)) & 1u);
}

W65816Stop w65816_run(W65816 *c, uint32_t limit)
{
    bool skip = c->skip_mark;
    c->skip_mark = false;
    c->stop_requested = false;
    c->limit = limit;
    while (c->t < c->limit) {
        if (CORE_UNLIKELY(c->reset_pending)) {
            run_reset(c);
            continue;
        }
        if (CORE_UNLIKELY(c->stopped)) {
            c->t = c->limit;
            break;
        }
        if (CORE_UNLIKELY(c->waiting)) {
            run_waiting(c);
            continue;
        }
        if (CORE_UNLIKELY(interrupt_due(c))) {
            INTERRUPT[mode(c)](c);
            skip = false;
            continue;
        }
        if (CORE_UNLIKELY(c->mark_count != 0) && !skip && marked(c, PB | PC)) {
            return W65816_STOP_MARK;
        }
        skip = false;
        EXECUTE[mode(c)](c, fetch(c));
    }
    return c->stop_requested ? W65816_STOP_REQUEST : W65816_STOP_LIMIT;
}

/* ---- API ---------------------------------------------------------------------------- */

void w65816_init(W65816 *c, const W65816Bus *bus)
{
    memset(c, 0, sizeof *c);
    c->bus = *bus;
    c->r.e = true;
    c->r.s = 0x01FFu;
    c->r.p = FM | FX | FI;
    c->io_cycles = 1;
    memset(c->speed, 1, sizeof c->speed);
    c->halt_at = W65816_NEVER;
    c->nmi_at = W65816_NEVER;
    c->irq_at = W65816_NEVER;
    c->int_at = W65816_NEVER;
    c->reset_pending = true;
}

void w65816_reset(W65816 *c)
{
    c->reset_pending = true;
}

void w65816_map(W65816 *c, unsigned page, const uint8_t *read, uint8_t *write, uint8_t speed)
{
    CORE_ASSERT(page < W65816_PAGE_COUNT);
    CORE_ASSERT(read != NULL || c->bus.read != NULL);
    CORE_ASSERT(write != NULL || c->bus.write != NULL);
    CORE_ASSERT(speed != 0);
    c->read[page] = read;
    c->write[page] = write;
    c->speed[page] = speed;
}

void w65816_set_mark(W65816 *c, uint32_t address, bool on)
{
    unsigned page = (address >> W65816_PAGE_SHIFT) & (W65816_PAGE_COUNT - 1u);
    unsigned bit = address & W65816_PAGE_MASK;
    uint8_t mask = (uint8_t)(1u << (bit & 7u));
    uint8_t *marks = c->marks[page];
    unsigned i;
    if (w65816_is_marked(c, address) == on) {
        return;
    }
    if (on) {
        if (marks == NULL) {
            marks = c->marks[page] = (uint8_t *)core_alloc(W65816_MARK_BYTES);
            memset(marks, 0, W65816_MARK_BYTES);
        }
        marks[bit >> 3] |= mask;
        c->mark_count++;
        return;
    }
    marks[bit >> 3] &= (uint8_t)~mask;
    c->mark_count--;
    for (i = 0; i < W65816_MARK_BYTES && marks[i] == 0; i++) {
    }
    if (i == W65816_MARK_BYTES) {   /* the page's last */
        core_free(marks);
        c->marks[page] = NULL;
    }
}

bool w65816_is_marked(const W65816 *c, uint32_t address)
{
    return marked(c, address & 0xFFFFFFu);
}

void w65816_clear_marks(W65816 *c)
{
    unsigned page;
    for (page = 0; page < W65816_PAGE_COUNT; page++) {
        core_free(c->marks[page]);
        c->marks[page] = NULL;
    }
    c->mark_count = 0;
}

void w65816_skip_mark(W65816 *c)
{
    c->skip_mark = true;
}

void w65816_request_stop(W65816 *c)
{
    c->stop_requested = true;
    c->limit = 0;
}

void w65816_nmi(W65816 *c, uint32_t at)
{
    c->nmi_at = at;
    update_int_at(c);
}

void w65816_set_irq(W65816 *c, uint32_t at)
{
    c->irq_at = at;
    update_int_at(c);
}

static uint32_t rebased(uint32_t time, uint32_t cycles)
{
    if (time == W65816_NEVER) {
        return time;
    }
    return time > cycles ? time - cycles : 0;
}

void w65816_rebase(W65816 *c, uint32_t cycles)
{
    c->t -= cycles;
    c->limit = rebased(c->limit, cycles);
    c->halt_at = rebased(c->halt_at, cycles);
    c->nmi_at = rebased(c->nmi_at, cycles);
    c->irq_at = rebased(c->irq_at, cycles);
    c->int_at = rebased(c->int_at, cycles);
    c->poll = rebased(c->poll, cycles);
}
