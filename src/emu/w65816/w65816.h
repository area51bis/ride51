/*
 * emu/w65816/w65816.h - The WDC 65816's CPU core (20 §6, D-138).
 *
 * An interpreter of the 65816: emulation and native mode, the M and X
 * widths, every opcode with its cycles. The SNES's 5A22 runs one; the
 * SA-1 another (20 §9).
 *
 * Every cycle is either a bus access (VDA or VPA high: a read or a
 * write at a 24-bit address) or an internal cycle (both low: nothing on
 * the bus, the emulation mode's dummy write of a read-modify-write
 * too). An access lasts its page's `speed` units of `t`, an internal
 * cycle `io_cycles`: the SNES's master cycles (6, 8 or 12 an access, 6
 * internal), or 1 and 1 to count the CPU's cycles.
 *
 * Memory is 4096 pages of 4 KB, each with a read side and a write side:
 * a host pointer (plain memory) or NULL, which sends the access to
 * W65816Bus.read or .write, called with `t` at the cycle's start; a
 * handler may add to `t` (a page whose registers are slower in part).
 *
 * Marked addresses (breakpoints) stop a run before their instruction;
 * unmarked code costs one test per instruction while any mark exists,
 * nothing when none does.
 *
 * Interrupts are lines with times (units of `t`): an NMI edge, and the
 * IRQ line's level from a time (the machine joins its sources). The CPU
 * polls them as its last cycle starts, with I as it is then; WAI waits
 * for either (an IRQ with I set ends it without being taken). RDY (the
 * DMAs) is `halt_at`: the first cycle at or after it calls
 * W65816Bus.halt.
 *
 * The W65816 struct is public so a machine embeds it and its callbacks
 * reach `t` and the registers directly; it must not be copied after
 * w65816_init. The owner rebases `t` (w65816_rebase) so it never wraps.
 *
 * Thread-safety: none; a CPU runs on its machine's emulation thread.
 */
#ifndef EMU_W65816_W65816_H
#define EMU_W65816_W65816_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define W65816_FLAG_C 0x01u
#define W65816_FLAG_Z 0x02u
#define W65816_FLAG_I 0x04u
#define W65816_FLAG_D 0x08u
#define W65816_FLAG_X 0x10u   /* index registers 8-bit; B (BRK) in emulation mode */
#define W65816_FLAG_M 0x20u   /* accumulator and memory 8-bit; always 1 in emulation mode */
#define W65816_FLAG_V 0x40u
#define W65816_FLAG_N 0x80u

#define W65816_PAGE_SHIFT 12
#define W65816_PAGE_SIZE  (1u << W65816_PAGE_SHIFT)
#define W65816_PAGE_MASK  (W65816_PAGE_SIZE - 1u)
#define W65816_PAGE_COUNT (0x1000000u >> W65816_PAGE_SHIFT)

#define W65816_NEVER 0xFFFFFFFFu   /* a time that never comes */

/* The vectors, in bank 0. */
#define W65816_VECTOR_COP_NATIVE   0xFFE4u
#define W65816_VECTOR_BRK_NATIVE   0xFFE6u
#define W65816_VECTOR_ABORT_NATIVE 0xFFE8u
#define W65816_VECTOR_NMI_NATIVE   0xFFEAu
#define W65816_VECTOR_IRQ_NATIVE   0xFFEEu
#define W65816_VECTOR_COP          0xFFF4u
#define W65816_VECTOR_ABORT        0xFFF8u
#define W65816_VECTOR_NMI          0xFFFAu
#define W65816_VECTOR_RESET        0xFFFCu
#define W65816_VECTOR_IRQ          0xFFFEu   /* BRK's too in emulation mode */

typedef struct W65816Regs {
    uint16_t a;            /* B:A, the high byte kept while M is set */
    uint16_t x, y;         /* high bytes 0 while X is set */
    uint16_t s;            /* high byte 01h in emulation mode */
    uint16_t d;            /* the direct page */
    uint16_t pc;
    uint8_t  dbr, pbr;     /* the data and program banks */
    uint8_t  p;            /* N V M X D I Z C; M and X 1 in emulation mode */
    bool     e;            /* emulation mode */
} W65816Regs;

typedef enum W65816Stop {
    W65816_STOP_LIMIT,     /* `t` reached the limit */
    W65816_STOP_REQUEST,   /* w65816_request_stop from a callback */
    W65816_STOP_MARK       /* a marked address, before the instruction at PBR:PC */
} W65816Stop;

#define W65816_MARK_BYTES (W65816_PAGE_SIZE / 8u)   /* a page's marks, a bit each */

typedef struct W65816 W65816;

/* The machine around the CPU. `read` and `write` are needed for the pages
 * without a pointer on that side, `halt` while `halt_at` is set. Each is
 * called with `t` at the cycle's start; the CPU adds the page's speed
 * after the call. `address` is 24 bits. */
typedef struct W65816Bus {
    void *user;
    uint8_t (*read)(void *user, W65816 *c, uint32_t address);
    void    (*write)(void *user, W65816 *c, uint32_t address, uint8_t value);
    /* RDY: a cycle at or past `halt_at`, before it runs; `length` is that
     * cycle's (an access's speed or io_cycles). The machine runs what
     * halted the CPU, adding its time to `t`, and sets `halt_at` again
     * (W65816_NEVER when done). */
    void (*halt)(void *user, W65816 *c, unsigned length);
    /* An NMI's, IRQ's or the reset's vector byte, read at `address` (bank 0) as `value`:
     * the byte the CPU takes (a chip that gives its own vectors: the SA-1); NULL: as read. */
    uint8_t (*vector)(void *user, W65816 *c, uint16_t address, uint8_t value);
    /* An interrupt sequence (BRK, COP, NMI, IRQ) about to read its vector at `address`
     * (bank 0): a debugger's interrupt breakpoints. NULL: none. */
    void (*interrupt)(void *user, W65816 *c, uint16_t address);
} W65816Bus;

struct W65816 {
    W65816Regs r;
    uint32_t  t;            /* the machine's time; the owner rebases it */
    uint32_t  limit;        /* the current run ends when t reaches it */
    uint32_t  halt_at;      /* RDY: the first cycle at or after it halts (W65816_NEVER) */
    uint32_t  io_cycles;    /* an internal cycle's length (1 after w65816_init) */
    uint32_t  cycles;       /* the CPU's cycles (accesses and internal ones); it wraps */
    uint32_t  interrupts;   /* interrupt sequences taken (BRK and COP too) */
    uint8_t   data;         /* the data bus's last byte (open bus) */
    bool      waiting;      /* WAI: until NMI or IRQ */
    bool      stopped;      /* STP: until a reset */
    bool      skip_mark;    /* the next run's first instruction ignores its mark */
    uint32_t  mark_count;
    uint8_t  *marks[W65816_PAGE_COUNT];        /* a page's marks (W65816_MARK_BYTES), or
                                                * NULL: none there */
    const uint8_t *read[W65816_PAGE_COUNT];    /* a page's base, or NULL: W65816Bus.read */
    uint8_t       *write[W65816_PAGE_COUNT];   /* a page's base, or NULL: W65816Bus.write */
    uint8_t   speed[W65816_PAGE_COUNT];        /* an access's length (1 after w65816_init) */
    W65816Bus bus;
    /* Private to the core. */
    uint32_t  nmi_at;       /* an NMI edge not taken yet, or W65816_NEVER */
    uint32_t  irq_at;       /* /IRQ low from then, or W65816_NEVER */
    uint32_t  int_at;       /* min(nmi_at, irq_at): one test before an instruction */
    uint32_t  poll;         /* the time the last instruction's last cycle started */
    bool      poll_i;       /* I as it was then */
    bool      reset_pending;
    bool      stop_requested;
};

/* Clears the CPU, takes the bus (copied); a reset sequence is pending, as
 * at power on. Pages start unmapped (NULL on both sides), each access and
 * internal cycle 1 unit long. */
void w65816_init(W65816 *c, const W65816Bus *bus);

/* /RESET: the next run starts with the reset sequence (emulation mode,
 * M, X and I set, D clear, the direct page and banks 0, PC from FFFCh).
 * Ends STP and WAI. */
void w65816_reset(W65816 *c);

/* A page's sides (`read` and `write` its 4 KB, or NULL for the bus) and
 * its accesses' length. */
void w65816_map(W65816 *c, unsigned page, const uint8_t *read, uint8_t *write, uint8_t speed);

/* Runs instructions while `t` < `limit` (the last one may end past it) or
 * until a callback stops it. */
W65816Stop w65816_run(W65816 *c, uint32_t limit);

/* From a callback during a run: the run ends after the current
 * instruction with W65816_STOP_REQUEST. */
void w65816_request_stop(W65816 *c);

/* The next edge on /NMI at `at`, replacing one not taken yet (W65816_NEVER:
 * none): the machine gives it ahead and takes it back if it is disabled. */
void w65816_nmi(W65816 *c, uint32_t at);

/* /IRQ low from `at`, or high (W65816_NEVER). */
void w65816_set_irq(W65816 *c, uint32_t at);

/* Subtracts `cycles` from `t` and every time the CPU holds (times
 * already past become 0). */
void w65816_rebase(W65816 *c, uint32_t cycles);

/* A mark at a 24-bit address (a page's marks allocated with its first,
 * freed with its last). */
void w65816_set_mark(W65816 *c, uint32_t address, bool marked);
bool w65816_is_marked(const W65816 *c, uint32_t address);
/* Removes every mark (their memory freed): the owner calls it before it
 * frees the CPU. */
void w65816_clear_marks(W65816 *c);
/* The first instruction of the next run ignores the mark at PBR:PC (going
 * on from a breakpoint). */
void w65816_skip_mark(W65816 *c);

CORE_EXTERN_C_END

#endif /* EMU_W65816_W65816_H */
