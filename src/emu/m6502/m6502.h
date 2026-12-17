/*
 * emu/m6502/m6502.h - The 6502 family's CPU core (18 §6, D-109).
 *
 * An interpreter of the NMOS 6502: every opcode, the undocumented ones
 * included, as the chip runs them. The variant is data (M6502Variant):
 * the NES's 2A03 is a 6502 without decimal mode.
 *
 * Every cycle is a bus access, as on the chip: a read or a write, the
 * dummy reads (an indexed address before its page is fixed, the stack
 * before a pull, the byte after an implied opcode) and the
 * read-modify-write's double write included, because the registers a
 * machine maps in memory act on each of them.
 *
 * Memory is 32 pages of 2 KB, each with a read side and a write side:
 * a host pointer (plain memory) or NULL, which sends the access to
 * M6502Bus.read or .write (registers, a mapper's writes to ROM). A plain
 * access costs a pointer and a mask.
 *
 * Interrupts are lines with times (cycles of `t`): the machine says when
 * an NMI edge or an IRQ source's level comes, and the CPU takes it where
 * the 6502 polls them, the next-to-last cycle of an instruction (18 §6);
 * an NMI by an interrupt sequence's fourth cycle takes it over, so the CPU
 * asks then for the edges the machine has not given yet (catch_up).
 * RDY (the DMAs) is `halt_at`: the first read cycle at or after it calls
 * M6502Bus.halt before reading (the 6502C's HALT: any cycle, a write's
 * too). SO (the 1541's BYTE READY) is a fall at a time too: it sets V,
 * seen by a BVC or BVS testing it in a later cycle and by any instruction
 * starting two cycles after it.
 *
 * The M6502 struct is public so a machine embeds it and its callbacks
 * reach `t` and the registers directly; it must not be copied after
 * m6502_init. The owner rebases `t` (m6502_rebase) so it never wraps.
 *
 * Thread-safety: none; a CPU runs on its machine's emulation thread.
 */
#ifndef EMU_M6502_M6502_H
#define EMU_M6502_M6502_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define M6502_FLAG_C 0x01u
#define M6502_FLAG_Z 0x02u
#define M6502_FLAG_I 0x04u
#define M6502_FLAG_D 0x08u
#define M6502_FLAG_B 0x10u   /* only in the byte pushed: 1 by BRK and PHP, 0 by an interrupt */
#define M6502_FLAG_U 0x20u   /* always 1 */
#define M6502_FLAG_V 0x40u
#define M6502_FLAG_N 0x80u

#define M6502_PAGE_SHIFT 11
#define M6502_PAGE_SIZE  (1u << M6502_PAGE_SHIFT)
#define M6502_PAGE_MASK  (M6502_PAGE_SIZE - 1u)
#define M6502_PAGE_COUNT 32

#define M6502_NEVER       0xFFFFFFFFu   /* a time that never comes */
#define M6502_IRQ_SOURCES 8

#define M6502_VECTOR_NMI   0xFFFAu
#define M6502_VECTOR_RESET 0xFFFCu
#define M6502_VECTOR_IRQ   0xFFFEu

/* A member of the family, as data. */
typedef struct M6502Variant {
    const char *name;
    bool        decimal;    /* D makes ADC and SBC (and ARR, RRA, ISC) decimal */
    uint8_t     lxa;        /* LXA's constant: the bits of A that take part */
    bool        halt_writes; /* HALT stops it on write cycles too (the 6502C's), not
                              * only on reads (RDY) */
    bool        blocks_nmi; /* an NMI that comes as a BRK's or an IRQ's sequence pushes P is
                             * lost (the Atari's, ANTIC's short NMI: Altirra's, Acid800) */
} M6502Variant;

extern const M6502Variant m6502_nmos;   /* the NMOS 6502 */
extern const M6502Variant m6502_2a03;   /* the NES's: no decimal mode */
extern const M6502Variant m6502_sally;  /* the Atari's 6502C: HALT on any cycle */

typedef struct M6502Regs {
    uint16_t pc;
    uint8_t  a, x, y, s;
    uint8_t  p;            /* N V U B D I Z C; U always 1, B always 0 here */
} M6502Regs;

typedef enum M6502MarkResult {
    M6502_MARK_RUN,        /* run the instruction at PC (or, if PC changed, look again) */
    M6502_MARK_STOP        /* stop before the instruction at PC */
} M6502MarkResult;

typedef enum M6502Stop {
    M6502_STOP_LIMIT,      /* `t` reached the limit */
    M6502_STOP_MARK,       /* a mark asked to stop, before the instruction at PC */
    M6502_STOP_REQUEST     /* m6502_request_stop from a callback */
} M6502Stop;

typedef struct M6502 M6502;

/* The machine around the CPU. `read` and `write` are needed for the pages
 * without a pointer on that side; `halt` while `halt_at` is set; `mark`
 * may be NULL (a mark then stops the CPU). Each is called with `t` at the
 * cycle the access happens; the CPU adds the cycle after the call. */
typedef struct M6502Bus {
    void *user;
    uint8_t (*read)(void *user, M6502 *c, uint16_t address);
    void    (*write)(void *user, M6502 *c, uint16_t address, uint8_t value);
    /* RDY: a read cycle at or past `halt_at`, before the CPU reads
     * `address` (a variant with halt_writes: a write cycle too, before it
     * writes `address`, `halt_write` set; RDY alone may leave it run).
     * The machine runs what halted the CPU, adding its cycles to `t`
     * (reading `address` again in each halted cycle where the chip does),
     * and sets `halt_at` again (M6502_NEVER when done). */
    void (*halt)(void *user, M6502 *c, uint16_t address);
    /* Before an instruction at a marked address (m6502_set_mark). */
    M6502MarkResult (*mark)(void *user, M6502 *c);
    /* An interrupt sequence's fourth cycle, before it chooses its vector
     * (an NMI by then takes it over): the machine gives the CPU the NMI
     * edges come by `t`, from what it runs lazily. May be NULL. */
    void (*catch_up)(void *user, M6502 *c);
    /* An interrupt sequence (an NMI's, an IRQ's, a BRK's) has read its vector, `vector`
     * the address it was read at: a debugger watching interrupts. May be NULL. */
    void (*interrupt)(void *user, M6502 *c, uint16_t vector);
} M6502Bus;

struct M6502 {
    M6502Regs r;
    uint32_t  t;            /* CPU cycles; the owner rebases it */
    uint32_t  limit;        /* the current run ends when t reaches it */
    uint32_t  halt_at;      /* RDY: the first read cycle at or after it halts (M6502_NEVER) */
    uint32_t  interrupts;   /* interrupt sequences taken (a debugger sees one came in) */
    uint8_t   data;         /* the data bus's last byte (open bus) */
    bool      halt_write;   /* in M6502Bus.halt: the cycle halted is a write (halt_writes) */
    bool      jammed;       /* a JAM opcode stopped the CPU until a reset */
    const uint8_t *read[M6502_PAGE_COUNT];    /* a page's base, or NULL: M6502Bus.read */
    uint8_t       *write[M6502_PAGE_COUNT];   /* a page's base, or NULL: M6502Bus.write */
    M6502Bus  bus;
    const M6502Variant *variant;
    /* Private to the core. */
    uint32_t  nmi_at;       /* an NMI edge not taken yet, or M6502_NEVER */
    uint32_t  irq_at;       /* the earliest IRQ window's start, or M6502_NEVER ... */
    uint32_t  irq_end;      /* ... and its end (the sources' windows that overlap it) */
    uint32_t  so_at;        /* a fall of SO not seen yet, or M6502_NEVER */
    uint32_t  int_at;       /* min(nmi_at, irq_at, so_at): one test before an instruction */
    uint32_t  irq_source[M6502_IRQ_SOURCES];
    uint32_t  irq_until[M6502_IRQ_SOURCES];
    uint32_t  poll;         /* the cycle the last instruction polled the lines at */
    bool      poll_i;       /* I as it was then */
    bool      polled;       /* false after an interrupt sequence: one instruction runs first */
    bool      reset_pending;
    bool      skip_mark;
    bool      stop_requested;
    uint32_t  mark_count;
    uint8_t   marks[65536 / 8];
};

/* Clears the CPU (A, X, Y, S and P zero but U), takes the variant and the
 * bus (copied); a reset sequence is pending, as at power on. Pages start
 * unmapped (NULL on both sides: every access goes to the bus). */
void m6502_init(M6502 *c, const M6502Variant *variant, const M6502Bus *bus);

/* /RESET: the next run starts with the reset sequence (7 cycles reading
 * the stack instead of writing it, S lowered by 3, I set, PC from FFFCh).
 * A jammed CPU runs again. */
void m6502_reset(M6502 *c);

/* A page's sides: `read` and `write` are its 2 KB, or NULL for the bus. */
void m6502_map(M6502 *c, unsigned page, const uint8_t *read, uint8_t *write);

/* Runs instructions while `t` < `limit` (the last one may end past it) or
 * until something stops it. */
M6502Stop m6502_run(M6502 *c, uint32_t limit);

/* From a callback during a run: the run ends after the current
 * instruction with M6502_STOP_REQUEST. */
void m6502_request_stop(M6502 *c);

/* An edge on /NMI at cycle `at` (an earlier one not taken yet stays). */
void m6502_nmi(M6502 *c, uint32_t at);

/* The edge given and not taken yet withdrawn (a machine that gave it ahead and then learns
 * it does not come: ANTIC's NMIEN cleared in time). */
void m6502_cancel_nmi(M6502 *c);

/* IRQ source `source` (0 to M6502_IRQ_SOURCES - 1) holds /IRQ low from
 * cycle `at`, or releases it (M6502_NEVER). */
void m6502_set_irq(M6502 *c, unsigned source, uint32_t at);

/* The same, low from `at` up to `until` (not included): a flag whose
 * clearing is already known. */
void m6502_set_irq_window(M6502 *c, unsigned source, uint32_t at, uint32_t until);

/* A fall of SO at cycle `at`: V set from the next cycle on (one not seen yet that came by the
 * current cycle sets V now; a later one is replaced). */
void m6502_set_overflow(M6502 *c, uint32_t at);

/* Subtracts `cycles` from `t` and every time the CPU holds (times
 * already past become 0). */
void m6502_rebase(M6502 *c, uint32_t cycles);

/* Marked addresses call M6502Bus.mark before their instruction runs
 * (breakpoints, traps). Unmarked code costs one test per instruction
 * while any mark exists, nothing when none does. */
void m6502_set_mark(M6502 *c, uint16_t address, bool marked);
void m6502_clear_marks(M6502 *c);
bool m6502_is_marked(const M6502 *c, uint16_t address);

/* The first instruction of the next run ignores the mark at PC (going on
 * from a stop at it). */
void m6502_skip_mark(M6502 *c);

CORE_EXTERN_C_END

#endif /* EMU_M6502_M6502_H */
