/*
 * emu/m68k/m68k.c - The 68000 interpreter (see m68k.h).
 *
 * The bus, the exceptions and the run loop; the instructions are in
 * m68k_exec.h, included once below. An opcode's handler comes from a
 * table of 65536 entries built at init from the instruction patterns
 * (their effective-address modes checked), so invalid encodings go to the
 * illegal instruction's handler without a test while running.
 *
 * The prefetch: between instructions IRD holds the opcode at PC and IRC
 * the word after it. An extension word is taken from IRC, which is
 * refilled from the next word (`ext`); an instruction's prefetch moves
 * IRC to IRD and refills IRC (`prefetch`). PC then names the word last
 * taken, so an address error's frame stacks it as the chip does.
 *
 * Address and bus errors end the instruction where they happen: the
 * access calls longjmp back to the run loop, which takes the exception.
 */
#include "emu/m68k/m68k.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

#define D(n) c->r.d[n]
#define A(n) c->r.a[n]
#define SR   c->r.sr
#define PC   c->r.pc

#define FC M68K_FLAG_C
#define FV M68K_FLAG_V
#define FZ M68K_FLAG_Z
#define FN M68K_FLAG_N
#define FX M68K_FLAG_X
#define FS M68K_FLAG_S
#define FT M68K_FLAG_T

/* An address or bus error's information word: R/W (a read), I/N (a
 * program fetch) and the function code. */
#define FAULT_READ        0x10u
#define FAULT_INSTRUCTION 0x08u

/* ---- Time and the bus ------------------------------------------------------------ */

/* `n` internal cycles. */
CORE_FORCE_INLINE void idle(M68k *c, unsigned n)
{
    c->t += n * c->unit;
}

static CORE_NOINLINE void halt(M68k *c)
{
    c->bus.halt(c->bus.user, c);
}

CORE_FORCE_INLINE unsigned fc_data(const M68k *c)
{
    return (SR & FS) ? M68K_FC_SUPER_DATA : M68K_FC_USER_DATA;
}

CORE_FORCE_INLINE unsigned fc_program(const M68k *c)
{
    return (SR & FS) ? M68K_FC_SUPER_PROGRAM : M68K_FC_USER_PROGRAM;
}

/* An address error: the access never starts; the run loop takes it. */
static CORE_NOINLINE CORE_NORETURN void address_error(M68k *c, uint32_t address,
                                                      unsigned info)
{
    c->fault_address = address;
    c->fault_info = (uint16_t)info;
    longjmp(c->fault, M68K_VECTOR_ADDRESS_ERROR);
}

/* A bus access of 4 cycles; `flags` M68K_ACCESS_*. */
CORE_FORCE_INLINE uint16_t bus_read(M68k *c, uint32_t address, unsigned flags)
{
    const uint8_t *base;
    uint16_t v;
    address &= M68K_ADDRESS_MASK;
    if (CORE_UNLIKELY(c->t >= c->halt_at)) {
        halt(c);
    }
    base = c->read[address >> M68K_PAGE_SHIFT];
    if (CORE_LIKELY(base != NULL)) {
        const uint8_t *p = base + (address & M68K_PAGE_MASK);
        v = (flags & M68K_ACCESS_BYTE) ? p[0] : (uint16_t)((p[0] << 8) | p[1]);
    } else {
        c->fault_address = address;
        c->fault_info = (uint16_t)(flags | FAULT_READ);
        v = c->bus.read(c->bus.user, c, address, flags);
    }
    c->t += 4u * c->unit;
    return v;
}

CORE_FORCE_INLINE void bus_write(M68k *c, uint32_t address, uint16_t value, unsigned flags)
{
    uint8_t *base;
    address &= M68K_ADDRESS_MASK;
    if (CORE_UNLIKELY(c->t >= c->halt_at)) {
        halt(c);
    }
    base = c->write[address >> M68K_PAGE_SHIFT];
    if (CORE_LIKELY(base != NULL)) {
        uint8_t *p = base + (address & M68K_PAGE_MASK);
        if (flags & M68K_ACCESS_BYTE) {
            p[0] = (uint8_t)value;
        } else {
            p[0] = (uint8_t)(value >> 8);
            p[1] = (uint8_t)value;
        }
    } else {
        c->fault_address = address;
        c->fault_info = (uint16_t)flags;
        c->bus.write(c->bus.user, c, address, value, flags);
    }
    c->t += 4u * c->unit;
}

/* Data accesses: a word's or long's address must be even. */
CORE_FORCE_INLINE uint8_t rd8(M68k *c, uint32_t address)
{
    return (uint8_t)bus_read(c, address, fc_data(c) | M68K_ACCESS_BYTE);
}

CORE_FORCE_INLINE uint16_t rd16(M68k *c, uint32_t address)
{
    if (CORE_UNLIKELY(address & 1u)) {
        address_error(c, address, FAULT_READ | fc_data(c));
    }
    return bus_read(c, address, fc_data(c));
}

CORE_FORCE_INLINE void wr8(M68k *c, uint32_t address, uint8_t value)
{
    bus_write(c, address, value, fc_data(c) | M68K_ACCESS_BYTE);
}

CORE_FORCE_INLINE void wr16(M68k *c, uint32_t address, uint16_t value)
{
    if (CORE_UNLIKELY(address & 1u)) {
        address_error(c, address, fc_data(c));
    }
    bus_write(c, address, value, fc_data(c));
}

/* A program word (the prefetch, PC-relative operands). */
CORE_FORCE_INLINE uint16_t fetch(M68k *c, uint32_t address)
{
    if (CORE_UNLIKELY(address & 1u)) {
        address_error(c, address, FAULT_READ | FAULT_INSTRUCTION | fc_program(c));
    }
    return bus_read(c, address, fc_program(c));
}

/* An extension word: IRC taken, refilled from the word after it. */
CORE_FORCE_INLINE uint16_t ext(M68k *c)
{
    uint16_t v = c->r.irc;
    PC += 2;
    c->r.irc = fetch(c, PC + 2);
    return v;
}

/* The instruction's prefetch: IRC to IRD, IRC refilled. */
CORE_FORCE_INLINE void prefetch(M68k *c)
{
    PC += 2;
    c->r.ird = c->r.irc;
    c->r.irc = fetch(c, PC + 2);
}

/* A jump's first fetch, at the target; `prefetch` then takes the second.
 * An odd target's address error stacks the target less 4, as the chip. */
CORE_FORCE_INLINE void jump(M68k *c, uint32_t target)
{
    PC = target - 4u;
    c->r.irc = fetch(c, target);
    PC = target - 2u;
}

/* ---- The status register ------------------------------------------------------- */

static void swap_stacks(M68k *c)
{
    uint32_t sp = A(7);
    if (SR & FS) {
        A(7) = c->r.ssp;
        c->r.usp = sp;
    } else {
        A(7) = c->r.usp;
        c->r.ssp = sp;
    }
}

static void set_sr(M68k *c, unsigned value)
{
    unsigned old = SR;
    SR = (uint16_t)(value & M68K_SR_BITS);
    if ((old ^ SR) & FS) {
        swap_stacks(c);
    }
}

/* ---- Exceptions ------------------------------------------------------------------ */

/* An exception's start: S set, T clear; the old SR given back. */
static uint16_t enter_supervisor(M68k *c)
{
    uint16_t old = SR;
    set_sr(c, (SR | FS) & ~FT);
    c->trace = false;
    c->stopped = false;
    c->exceptions++;
    return old;
}

/* The vector read and the handler's first two words fetched. */
static void vector_jump(M68k *c, unsigned vector)
{
    uint32_t target;
    if (CORE_UNLIKELY(c->bus.exception != NULL)) {
        c->bus.exception(c->bus.user, c, vector);
    }
    target = (uint32_t)rd16(c, vector * 4u) << 16;
    target |= rd16(c, vector * 4u + 2u);
    jump(c, target);
    idle(c, 2);
    prefetch(c);
}

/* A group 1 or 2 exception (traps, illegal opcodes, privilege, trace),
 * after the internal cycles of the instruction's own that lead to it:
 * PC's low word, SR, PC's high word stacked, the vector taken. */
static void exception(M68k *c, unsigned vector, uint32_t pc)
{
    uint16_t sr = enter_supervisor(c);
    A(7) -= 6;
    wr16(c, A(7) + 4u, (uint16_t)pc);
    wr16(c, A(7), sr);
    wr16(c, A(7) + 2u, (uint16_t)(pc >> 16));
    vector_jump(c, vector);
}

/* An address or bus error (group 0), after longjmp: its 14-byte frame. A
 * second one before the handler's first instruction halts the CPU. */
static void fault_exception(M68k *c, unsigned vector)
{
    uint32_t address = c->fault_address;
    uint16_t sr, info;
    if (c->in_fault) {
        c->halted = true;
        return;
    }
    c->in_fault = true;
    info = (uint16_t)((c->ir & 0xFFE0u) | (c->fault_info & 0x1Fu));
    sr = enter_supervisor(c);
    idle(c, 4);
    A(7) -= 14;
    wr16(c, A(7) + 12u, (uint16_t)PC);
    wr16(c, A(7) + 8u, sr);
    wr16(c, A(7) + 10u, (uint16_t)(PC >> 16));
    wr16(c, A(7) + 6u, c->ir);
    wr16(c, A(7) + 4u, (uint16_t)address);
    wr16(c, A(7), info);
    wr16(c, A(7) + 2u, (uint16_t)(address >> 16));
    vector_jump(c, vector);
    c->in_fault = false;
}

/* An interrupt of `level`: PC's low word stacked, the acknowledge, SR and
 * PC's high word, the vector. */
static void interrupt(M68k *c, unsigned level)
{
    uint32_t pc = c->stopped ? PC + 2u : PC;
    uint16_t sr = enter_supervisor(c);
    unsigned vector;
    c->interrupts++;
    SR = (uint16_t)((SR & ~M68K_SR_MASK) | (level << 8));
    idle(c, 6);
    A(7) -= 6;
    wr16(c, A(7) + 4u, (uint16_t)pc);
    if (c->bus.acknowledge != NULL) {
        vector = c->bus.acknowledge(c->bus.user, c, level);
    } else {
        vector = M68K_VECTOR_AUTOVECTOR + level;
    }
    c->t += 4u * c->unit;
    idle(c, 4);
    wr16(c, A(7), sr);
    wr16(c, A(7) + 2u, (uint16_t)(pc >> 16));
    vector_jump(c, vector);
}

/* The reset (40 cycles, six reads): SSP and PC from the first two longs,
 * the prefetch filled. */
static void reset_sequence(M68k *c)
{
    uint32_t sp, pc;
    c->pending = 0;
    c->halted = false;
    c->stopped = false;
    set_sr(c, (SR | FS | M68K_SR_MASK) & ~FT);
    idle(c, 16);
    c->in_fault = true;   /* a fault now halts */
    sp = (uint32_t)rd16(c, 0) << 16;
    sp |= rd16(c, 2);
    pc = (uint32_t)rd16(c, 4) << 16;
    pc |= rd16(c, 6);
    A(7) = sp;
    jump(c, pc);
    prefetch(c);
    c->in_fault = false;
}

/* The reset, or the prefetch refilled after m68k_set_pc. */
static void run_pending(M68k *c)
{
    if (c->pending & M68K_PENDING_RESET) {
        reset_sequence(c);
        return;
    }
    c->pending = 0;
    jump(c, PC);
    prefetch(c);
}

/* An interrupt above the mask is waiting (level 7 on its edge). */
CORE_FORCE_INLINE bool interrupt_due(const M68k *c)
{
    unsigned mask = (SR & M68K_SR_MASK) >> 8;
    return c->ipl_at <= c->t && (c->ipl > mask || (c->ipl == 7 && c->ipl_taken != 7));
}

#include "emu/m68k/m68k_exec.h"

/* ---- The run loop -------------------------------------------------------------- */

CORE_FORCE_INLINE bool marked(const M68k *c, uint32_t address)
{
    const uint8_t *marks = c->marks[address >> M68K_PAGE_SHIFT];
    unsigned word = (address & M68K_PAGE_MASK) >> 1;
    return marks != NULL && (marks[word >> 3] & (1u << (word & 7u))) != 0;
}

/* STOP or a halt: time passes to the limit or to an interrupt. */
static void run_idle(M68k *c)
{
    if (!c->halted && c->ipl_at < c->limit && c->ipl_at > c->t) {
        c->t = c->ipl_at;
        return;
    }
    if (c->halted || !interrupt_due(c)) {
        c->t = c->limit;
    }
}

/* A level 7 interrupt is taken once while the level stays at 7. */
static void take_interrupt(M68k *c)
{
    unsigned level = c->ipl;
    c->ipl_taken = (uint8_t)level;
    interrupt(c, level);
}

M68kStop m68k_run(M68k *c, uint32_t limit)
{
    int vector;
    c->limit = limit;
    c->stop_requested = false;
    vector = setjmp(c->fault);
    if (vector != 0) {
        fault_exception(c, (unsigned)vector);
    }
    while (c->t < c->limit) {
        if (CORE_UNLIKELY(c->pending != 0)) {
            run_pending(c);
            continue;
        }
        if (CORE_UNLIKELY(c->stopped || c->halted)) {
            if (!c->halted && interrupt_due(c)) {
                take_interrupt(c);
            } else {
                run_idle(c);
            }
            continue;
        }
        if (CORE_UNLIKELY(c->ipl_at <= c->t) && interrupt_due(c)) {
            take_interrupt(c);
            c->skip_mark = false;
            continue;
        }
        if (c->ipl < 7) {
            c->ipl_taken = 0;
        }
        if (CORE_UNLIKELY(c->mark_count != 0) && !c->skip_mark &&
            marked(c, PC & M68K_ADDRESS_MASK)) {
            return M68K_STOP_MARK;
        }
        c->skip_mark = false;
        c->trace = (SR & FT) != 0;
        c->ir = c->r.ird;
        c->instructions++;
        PATTERNS[c->decode[c->ir]].fn(c, c->ir);
        if (CORE_UNLIKELY(c->trace)) {
            idle(c, 4);
            exception(c, M68K_VECTOR_TRACE, PC);
        }
    }
    return c->stop_requested ? M68K_STOP_REQUEST : M68K_STOP_LIMIT;
}

/* ---- API ---------------------------------------------------------------------------- */

void m68k_init(M68k *c, const M68kBus *bus)
{
    memset(c, 0, sizeof *c);
    c->bus = *bus;
    c->r.sr = FS | M68K_SR_MASK;
    c->unit = 1;
    c->tas_write = true;
    c->halt_at = M68K_NEVER;
    c->ipl_at = M68K_NEVER;
    c->pending = M68K_PENDING_RESET;
    build_decode(c);
}

void m68k_reset(M68k *c)
{
    c->pending = M68K_PENDING_RESET;
}

void m68k_map(M68k *c, unsigned page, const uint8_t *read, uint8_t *write)
{
    CORE_ASSERT(page < M68K_PAGE_COUNT);
    CORE_ASSERT(read != NULL || c->bus.read != NULL);
    CORE_ASSERT(write != NULL || c->bus.write != NULL);
    c->read[page] = read;
    c->write[page] = write;
}

void m68k_request_stop(M68k *c)
{
    c->stop_requested = true;
    c->limit = 0;
}

void m68k_bus_error(M68k *c)
{
    longjmp(c->fault, M68K_VECTOR_BUS_ERROR);
}

void m68k_set_ipl(M68k *c, unsigned level, uint32_t at)
{
    uint32_t seen = M68K_IPL_SAMPLE * c->unit;
    CORE_ASSERT(level <= 7);
    c->ipl = (uint8_t)level;
    c->ipl_at = level == 0 || at >= M68K_NEVER - seen ? M68K_NEVER : at + seen;
}

void m68k_set_sr(M68k *c, unsigned sr)
{
    set_sr(c, sr);
}

uint32_t m68k_usp(const M68k *c)
{
    return (SR & FS) ? c->r.usp : A(7);
}

uint32_t m68k_ssp(const M68k *c)
{
    return (SR & FS) ? A(7) : c->r.ssp;
}

void m68k_set_usp(M68k *c, uint32_t value)
{
    if (SR & FS) {
        c->r.usp = value;
    } else {
        A(7) = value;
    }
}

void m68k_set_ssp(M68k *c, uint32_t value)
{
    if (SR & FS) {
        A(7) = value;
    } else {
        c->r.ssp = value;
    }
}

void m68k_set_pc(M68k *c, uint32_t address)
{
    PC = address;
    c->stopped = false;
    c->pending |= M68K_PENDING_REFILL;
}

static uint32_t rebased(uint32_t time, uint32_t cycles)
{
    if (time == M68K_NEVER) {
        return time;
    }
    return time > cycles ? time - cycles : 0;
}

void m68k_rebase(M68k *c, uint32_t cycles)
{
    c->t -= cycles;
    c->limit = rebased(c->limit, cycles);
    c->halt_at = rebased(c->halt_at, cycles);
    c->ipl_at = rebased(c->ipl_at, cycles);
}

void m68k_set_mark(M68k *c, uint32_t address, bool on)
{
    unsigned page, word, i;
    uint8_t mask, *marks;
    address &= M68K_ADDRESS_MASK;
    page = address >> M68K_PAGE_SHIFT;
    word = (address & M68K_PAGE_MASK) >> 1;
    mask = (uint8_t)(1u << (word & 7u));
    marks = c->marks[page];
    if (marked(c, address) == on) {
        return;
    }
    if (on) {
        if (marks == NULL) {
            marks = c->marks[page] = (uint8_t *)core_alloc(M68K_MARK_BYTES);
            memset(marks, 0, M68K_MARK_BYTES);
        }
        marks[word >> 3] |= mask;
        c->mark_count++;
        return;
    }
    marks[word >> 3] &= (uint8_t)~mask;
    c->mark_count--;
    for (i = 0; i < M68K_MARK_BYTES && marks[i] == 0; i++) {
    }
    if (i == M68K_MARK_BYTES) {   /* the page's last */
        core_free(marks);
        c->marks[page] = NULL;
    }
}

bool m68k_is_marked(const M68k *c, uint32_t address)
{
    return marked(c, address & M68K_ADDRESS_MASK);
}

void m68k_clear_marks(M68k *c)
{
    unsigned page;
    for (page = 0; page < M68K_PAGE_COUNT; page++) {
        core_free(c->marks[page]);
        c->marks[page] = NULL;
    }
    c->mark_count = 0;
}

void m68k_skip_mark(M68k *c)
{
    c->skip_mark = true;
}
