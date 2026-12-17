/*
 * emu/m68k/m68k.h - The Motorola 68000's CPU core (21 §2, D-149).
 *
 * An interpreter of the 68000, exact to the bus cycle: every instruction
 * makes the accesses the chip makes, in its order, with its internal
 * cycles between them, and the two-word prefetch (IRD, IRC) as the chip
 * keeps it. Address errors, privilege violations, the illegal and line A
 * and F opcodes, TRAP, TRAPV, CHK, division by zero, trace and the seven
 * interrupt levels are taken as the chip takes them, their stack frames
 * written in its order. The Mega Drive runs one; the Atari ST and the
 * Amiga 500 later.
 *
 * Time `t` counts units of the machine's clock: a CPU cycle lasts `unit`
 * of them (the Mega Drive's master clock: 7; 1 counts the CPU's cycles).
 * A bus access lasts four cycles with an immediate DTACK; a machine's
 * handler adds its wait states to `t`.
 *
 * Memory is 4096 pages of 4 KB over the 24-bit bus, each with a read side
 * and a write side: a host pointer to the page's bytes in the 68000's
 * order (big-endian), or NULL, which sends the access to M68kBus.read or
 * .write, called with `t` at the access's start.
 *
 * Marked addresses (breakpoints) stop a run before their instruction;
 * unmarked code costs one test per instruction while any mark exists.
 *
 * The M68k struct is public so a machine embeds it and its callbacks
 * reach `t` and the registers directly; it must not be copied after
 * m68k_init. The owner rebases `t` (m68k_rebase) so it never wraps.
 *
 * Thread-safety: none; a CPU runs on its machine's emulation thread.
 */
#ifndef EMU_M68K_M68K_H
#define EMU_M68K_M68K_H

#include "core/defs.h"

#include <setjmp.h>

CORE_EXTERN_C_BEGIN

#define M68K_FLAG_C 0x0001u
#define M68K_FLAG_V 0x0002u
#define M68K_FLAG_Z 0x0004u
#define M68K_FLAG_N 0x0008u
#define M68K_FLAG_X 0x0010u
#define M68K_SR_MASK 0x0700u   /* the interrupt mask */
#define M68K_FLAG_S 0x2000u    /* supervisor */
#define M68K_FLAG_T 0x8000u    /* trace */
#define M68K_SR_BITS 0xA71Fu   /* the bits SR keeps */

#define M68K_PAGE_SHIFT 12
#define M68K_PAGE_SIZE  (1u << M68K_PAGE_SHIFT)
#define M68K_PAGE_MASK  (M68K_PAGE_SIZE - 1u)
#define M68K_PAGE_COUNT (0x1000000u >> M68K_PAGE_SHIFT)
#define M68K_ADDRESS_MASK 0xFFFFFFu

#define M68K_NEVER 0xFFFFFFFFu   /* a time that never comes */

/* The function codes an access posts (FC2-FC0). */
#define M68K_FC_USER_DATA       1u
#define M68K_FC_USER_PROGRAM    2u
#define M68K_FC_SUPER_DATA      5u
#define M68K_FC_SUPER_PROGRAM   6u
#define M68K_FC_CPU             7u   /* the interrupt acknowledge */

/* An access's flags, as the bus handlers see them. */
#define M68K_ACCESS_FC    0x07u   /* its function code */
#define M68K_ACCESS_BYTE  0x08u   /* a byte: UDS (even address) or LDS (odd) */
#define M68K_ACCESS_RMW   0x10u   /* TAS's read and write, one indivisible cycle */

/* The exception vectors (numbers; their address is 4 times). */
#define M68K_VECTOR_BUS_ERROR      2u
#define M68K_VECTOR_ADDRESS_ERROR  3u
#define M68K_VECTOR_ILLEGAL        4u
#define M68K_VECTOR_ZERO_DIVIDE    5u
#define M68K_VECTOR_CHK            6u
#define M68K_VECTOR_TRAPV          7u
#define M68K_VECTOR_PRIVILEGE      8u
#define M68K_VECTOR_TRACE          9u
#define M68K_VECTOR_LINE_A        10u
#define M68K_VECTOR_LINE_F        11u
#define M68K_VECTOR_UNINITIALIZED 15u
#define M68K_VECTOR_SPURIOUS      24u
#define M68K_VECTOR_AUTOVECTOR    24u   /* plus the level: 25-31 */
#define M68K_VECTOR_TRAP          32u   /* plus the number: 32-47 */

typedef struct M68kRegs {
    uint32_t d[8];
    uint32_t a[8];      /* a[7]: the active stack pointer (SSP or USP by S) */
    uint32_t usp;       /* the user stack pointer while S is set */
    uint32_t ssp;       /* the supervisor's while S is clear */
    uint32_t pc;        /* the address of the instruction in IRD */
    uint16_t sr;
    uint16_t ird;       /* the instruction about to run */
    uint16_t irc;       /* the word after it, prefetched */
} M68kRegs;

typedef enum M68kStop {
    M68K_STOP_LIMIT,     /* `t` reached the limit */
    M68K_STOP_REQUEST,   /* m68k_request_stop from a callback */
    M68K_STOP_MARK       /* a marked address, before the instruction at PC */
} M68kStop;

#define M68K_MARK_BYTES (M68K_PAGE_SIZE / 16u)   /* a page's marks, a bit per word */

#define M68K_PENDING_RESET  0x01u   /* the reset sequence */
#define M68K_PENDING_REFILL 0x02u   /* the prefetch filled from PC (m68k_set_pc) */

typedef struct M68k M68k;

/* The machine around the CPU. `read` and `write` are needed for the pages
 * without a pointer on that side, `halt` while `halt_at` is set. Each is
 * called with `t` at the access's start; the CPU adds the access's four
 * cycles after the call. `address` is 24 bits: a word's even, a byte's
 * either; `flags` are M68K_ACCESS_*. A byte read returns its byte in the
 * low 8 bits; a byte write gives it there. */
typedef struct M68kBus {
    void *user;
    uint16_t (*read)(void *user, M68k *c, uint32_t address, unsigned flags);
    void     (*write)(void *user, M68k *c, uint32_t address, uint16_t value, unsigned flags);
    /* The interrupt acknowledge of `level` (1-7): the vector number the
     * device gives, or M68K_VECTOR_AUTOVECTOR + level (VPA), or
     * M68K_VECTOR_SPURIOUS. The handler may add to `t` (an autovector's
     * E-clock synchronisation). NULL: autovectors. */
    unsigned (*acknowledge)(void *user, M68k *c, unsigned level);
    /* BR: an access at or past `halt_at`, before it starts. The machine
     * runs what took the bus, adding its time to `t`, and sets `halt_at`
     * again (M68K_NEVER when done). */
    void (*halt)(void *user, M68k *c);
    /* RESET's output: the devices reset (124 cycles of it). NULL: none. */
    void (*reset)(void *user, M68k *c);
    /* An exception about to read its vector `vector`: a debugger's
     * exception breakpoints. NULL: none. */
    void (*exception)(void *user, M68k *c, unsigned vector);
} M68kBus;

struct M68k {
    M68kRegs  r;
    uint32_t  t;            /* the machine's time; the owner rebases it */
    uint32_t  limit;        /* the current run ends when t reaches it */
    uint32_t  halt_at;      /* BR: the first access at or after it halts (M68K_NEVER) */
    uint32_t  unit;         /* a CPU cycle's length in units of `t` (1 after m68k_init) */
    uint32_t  instructions; /* instructions run; it wraps */
    uint32_t  exceptions;   /* exceptions taken (interrupts, traps, errors) */
    uint32_t  interrupts;   /* interrupts taken; it wraps */
    bool      tas_write;    /* TAS writes its byte back (true after m68k_init; the Mega
                             * Drive's bus drops the write, its cycle still taken) */
    bool      stopped;      /* STOP: until an interrupt above the mask, or a reset */
    bool      halted;       /* a double fault: until a reset */
    bool      skip_mark;    /* the next run's first instruction ignores its mark */
    uint32_t  mark_count;
    uint8_t  *marks[M68K_PAGE_COUNT];         /* a page's marks (M68K_MARK_BYTES), or
                                               * NULL: none there */
    const uint8_t *read[M68K_PAGE_COUNT];     /* a page's base, or NULL: M68kBus.read */
    uint8_t       *write[M68K_PAGE_COUNT];    /* a page's base, or NULL: M68kBus.write */
    M68kBus   bus;
    /* Private to the core. */
    uint32_t  ipl_at;       /* the level `ipl` from then, or M68K_NEVER */
    uint8_t   ipl;          /* the interrupt level asked (0-7) */
    uint8_t   ipl_taken;    /* level 7's edge: the level last taken while it held */
    bool      trace;        /* T was set as the instruction started */
    uint8_t   pending;      /* M68K_PENDING_*: done before the next instruction */
    bool      stop_requested;
    bool      in_fault;     /* a group 0 exception's frame being written */
    uint16_t  ir;           /* the instruction running (IRD as it started) */
    uint16_t  fault_info;   /* an address or bus error's: the access's R/W, I/N and FC */
    uint32_t  fault_address;
    jmp_buf   fault;        /* where an address or bus error ends the instruction */
    uint8_t   decode[0x10000];   /* an opcode's handler (an index of the core's) */
};

/* Clears the CPU, takes the bus (copied); a reset is pending, as at power
 * on. Pages start unmapped (NULL on both sides), a cycle 1 unit long. */
void m68k_init(M68k *c, const M68kBus *bus);

/* /RESET: the next run starts with the reset (S set, T clear, the mask 7,
 * SSP from 000000h, PC from 000004h). Ends STOP and a halt. */
void m68k_reset(M68k *c);

/* A page's sides: `read` and `write` its 4 KB, or NULL for the bus. */
void m68k_map(M68k *c, unsigned page, const uint8_t *read, uint8_t *write);

/* Runs instructions while `t` < `limit` (the last one may end past it) or
 * until a callback stops it. */
M68kStop m68k_run(M68k *c, uint32_t limit);

/* From a callback during a run: the run ends after the current
 * instruction with M68K_STOP_REQUEST. */
void m68k_request_stop(M68k *c);

/* From a read or write handler: /BERR, the access ends in a bus error
 * (never returns). */
CORE_NORETURN void m68k_bus_error(M68k *c);

/* The interrupt level on IPL2-IPL0 (0: none, 7: the NMI's edge) from `at`. The chip
 * decides at an instruction's last microcycle, 2 cycles before its end (MAME's microcode
 * core: the interrupt latched as IR goes to IRD): a level taken at the end of an
 * instruction only if it came at least that early, else after the next. */
#define M68K_IPL_SAMPLE 2u

void m68k_set_ipl(M68k *c, unsigned level, uint32_t at);

/* SR written whole: S's change swaps the stack pointers. */
void m68k_set_sr(M68k *c, unsigned sr);

/* The stack pointers whichever is active. */
uint32_t m68k_usp(const M68k *c);
uint32_t m68k_ssp(const M68k *c);
void m68k_set_usp(M68k *c, uint32_t value);
void m68k_set_ssp(M68k *c, uint32_t value);

/* PC set to `address`: the next run starts by filling the prefetch from
 * it, as a jump does (8 cycles: a debugger's "set next statement", a
 * loader). */
void m68k_set_pc(M68k *c, uint32_t address);

/* Subtracts `cycles` from `t` and every time the CPU holds (times
 * already past become 0). */
void m68k_rebase(M68k *c, uint32_t cycles);

/* A mark at an even 24-bit address (a page's marks allocated with its
 * first, freed with its last). */
void m68k_set_mark(M68k *c, uint32_t address, bool marked);
bool m68k_is_marked(const M68k *c, uint32_t address);
/* Removes every mark (their memory freed): the owner calls it before it
 * frees the CPU. */
void m68k_clear_marks(M68k *c);
/* The first instruction of the next run ignores the mark at PC (going on
 * from a breakpoint). */
void m68k_skip_mark(M68k *c);

CORE_EXTERN_C_END

#endif /* EMU_M68K_M68K_H */
