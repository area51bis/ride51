/*
 * emu/sm83/sm83.h - The Sharp SM83's CPU core (23 §2.1, D-147).
 *
 * An interpreter of the SM83, the Game Boy's CPU: every opcode and CB
 * opcode, exact to the machine cycle. Each machine cycle is a read, a
 * write or an internal cycle at its own time, in the chip's order; the
 * opcode the chip fetches in an instruction's last cycle is counted as
 * the next instruction's first, the same time on the bus.
 *
 * Time `t` counts units of the machine's clock: a machine cycle lasts
 * `unit` of them (the Game Boy's dot clock: 4, the Color's double speed:
 * 2; 1 after sm83_init counts machine cycles).
 *
 * Memory is 16 pages of 4 KB, each with a read side and a write side: a
 * host pointer (plain memory) or NULL, which sends the access to
 * Sm83Bus.read or .write, called with `t` at the cycle's start.
 *
 * The interrupt controller is the CPU's: IE, IF, IME, EI's delay, HALT
 * (and its bug), the dispatch. Devices are lazy: a source raises its IF
 * bit at a time given ahead (sm83_raise_at), so nothing is looked at per
 * cycle.
 *
 * The Sm83 struct is public so a machine embeds it and its callbacks
 * reach `t` and the registers directly; it must not be copied after
 * sm83_init. The owner rebases `t` (sm83_rebase) so it never wraps.
 *
 * Thread-safety: none; a CPU runs on its machine's emulation thread.
 */
#ifndef EMU_SM83_SM83_H
#define EMU_SM83_SM83_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define SM83_FLAG_C 0x10u
#define SM83_FLAG_H 0x20u
#define SM83_FLAG_N 0x40u
#define SM83_FLAG_Z 0x80u

#define SM83_PAGE_SHIFT 12
#define SM83_PAGE_SIZE  (1u << SM83_PAGE_SHIFT)
#define SM83_PAGE_MASK  (SM83_PAGE_SIZE - 1u)
#define SM83_PAGE_COUNT 16

#define SM83_NEVER 0xFFFFFFFFu   /* a time that never comes */

/* The interrupts: IE's and IF's bits, by priority; the vector of source n
 * is 40h + 8n. */
#define SM83_INT_VBLANK 0u
#define SM83_INT_STAT   1u
#define SM83_INT_TIMER  2u
#define SM83_INT_SERIAL 3u
#define SM83_INT_JOYPAD 4u
#define SM83_INT_COUNT  5u
#define SM83_INT_MASK   0x1Fu

/* A register pair; `b.h` is the high register (A, B, D, H). The hosts in
 * scope are little-endian (sm83.c checks it). */
typedef union Sm83Pair {
    uint16_t w;
    struct { uint8_t l, h; } b;
} Sm83Pair;

/* The order is the core's (its 8-bit registers by their byte). */
typedef struct Sm83Regs {
    Sm83Pair bc, de, hl, af;   /* F's low nibble always 0 */
    uint16_t sp, pc;
} Sm83Regs;

typedef enum Sm83MarkResult {
    SM83_MARK_RUN,         /* run the instruction at PC (or, if PC changed, look again) */
    SM83_MARK_STOP         /* stop before the instruction at PC */
} Sm83MarkResult;

typedef enum Sm83Stop {
    SM83_STOP_LIMIT,       /* `t` reached the limit */
    SM83_STOP_MARK,        /* a mark asked to stop, before the instruction at PC */
    SM83_STOP_REQUEST      /* sm83_request_stop from a callback */
} Sm83Stop;

typedef struct Sm83 Sm83;

/* The machine around the CPU. `read` and `write` are needed for the pages
 * without a pointer on that side; the others may be NULL. `read` and
 * `write` are called with `t` at the cycle's start; the CPU adds the
 * cycle after the call. */
typedef struct Sm83Bus {
    void *user;
    uint8_t (*read)(void *user, Sm83 *c, uint16_t address);
    void    (*write)(void *user, Sm83 *c, uint16_t address, uint8_t value);
    /* Before an instruction at a marked address (sm83_set_mark). NULL: a
     * mark stops the CPU. */
    Sm83MarkResult (*mark)(void *user, Sm83 *c);
    /* STOP has run (PC after its opcode): the machine's to do (the
     * Color's speed switch, DIV's reset, sm83_set_stopped). NULL: none. */
    void (*stop)(void *user, Sm83 *c);
    /* An interrupt's dispatch has chosen its vector (40h-60h, or 0000h
     * when cancelled): a debugger watching interrupts. NULL: none. */
    void (*interrupt)(void *user, Sm83 *c, uint16_t vector);
} Sm83Bus;

struct Sm83 {
    Sm83Regs r;
    uint32_t t;            /* the machine's time; the owner rebases it */
    uint32_t limit;        /* the current run ends when t reaches it */
    uint32_t unit;         /* a machine cycle's length in units of `t` */
    uint32_t interrupts;   /* dispatches made (a debugger sees one came in); it wraps */
    uint8_t  ie;           /* IE (FFFFh), all 8 bits kept */
    bool     ime;
    bool     halted;       /* HALT: until IE & IF */
    bool     stopped;      /* STOP's low-power mode: until the machine ends it */
    bool     locked;       /* an illegal opcode: until a reset */
    const uint8_t *read[SM83_PAGE_COUNT];    /* a page's base, or NULL: Sm83Bus.read */
    uint8_t       *write[SM83_PAGE_COUNT];   /* a page's base, or NULL: Sm83Bus.write */
    Sm83Bus  bus;
    /* Private to the core. */
    uint8_t  iflags;       /* IF's five bits, raised up to `raise_min` */
    uint8_t  pending;      /* SM83_PENDING_*: a reason to look before an instruction */
    bool     skip_mark;
    bool     stop_requested;
    uint32_t raise_min;    /* the earliest of raise_at */
    uint32_t raise_at[SM83_INT_COUNT];
    uint32_t mark_count;
    uint8_t  marks[65536 / 8];
};

/* Clears the CPU (registers zero, IME clear), takes the bus (copied). A
 * machine cycle 1 unit long; pages start unmapped (NULL on both sides:
 * every access goes to the bus). */
void sm83_init(Sm83 *c, const Sm83Bus *bus);

/* A reset: PC 0000h, IME, IE and IF clear, HALT, STOP and a lock left;
 * the other registers kept. */
void sm83_reset(Sm83 *c);

/* A page's sides: `read` and `write` are its 4 KB, or NULL for the bus. */
void sm83_map(Sm83 *c, unsigned page, const uint8_t *read, uint8_t *write);

/* Runs instructions while `t` < `limit` (the last one may end past it) or
 * until something stops it. Halted, stopped or locked, `t` goes on by
 * whole machine cycles to the next interrupt or the limit. */
Sm83Stop sm83_run(Sm83 *c, uint32_t limit);

/* From a callback during a run: the run ends after the current
 * instruction with SM83_STOP_REQUEST. */
void sm83_request_stop(Sm83 *c);

/* Source `source` (SM83_INT_*) raises its IF bit at `at` (now if past);
 * SM83_NEVER withdraws a time given and not come yet. One time per
 * source: a later call replaces one not come by `t` (one come is raised
 * first). */
void sm83_raise_at(Sm83 *c, unsigned source, uint32_t at);

/* IF's five bits as they are at `t` (the times come by then raised). */
uint8_t sm83_if(Sm83 *c);

/* IF written at `t` (the times come by then raised first). */
void sm83_set_if(Sm83 *c, uint8_t value);

/* IE written. */
void sm83_set_ie(Sm83 *c, uint8_t value);

/* IME set or cleared at once (a loader, a debugger; EI's delay dropped). */
void sm83_set_ime(Sm83 *c, bool enabled);

/* STOP's low-power mode entered or left (the machine's: the pad ends it). */
void sm83_set_stopped(Sm83 *c, bool stopped);

/* Subtracts `units` from `t` and every time the CPU holds (times
 * already past become 0). */
void sm83_rebase(Sm83 *c, uint32_t units);

/* Marked addresses call Sm83Bus.mark before their instruction runs
 * (breakpoints). Unmarked code costs one test per instruction while any
 * mark exists, nothing when none does. */
void sm83_set_mark(Sm83 *c, uint16_t address, bool marked);
void sm83_clear_marks(Sm83 *c);
bool sm83_is_marked(const Sm83 *c, uint16_t address);

/* The first instruction of the next run ignores the mark at PC (going on
 * from a stop at it). */
void sm83_skip_mark(Sm83 *c);

/* Pending reasons to look before an instruction (internal, in `pending`). */
#define SM83_PENDING_INT      0x01u   /* IME and IE & IF */
#define SM83_PENDING_EI       0x02u   /* EI ran: IME set after the next instruction */
#define SM83_PENDING_EI_NEXT  0x04u   /* IME set before the next instruction */
#define SM83_PENDING_IDLE     0x08u   /* halted, stopped or locked */
#define SM83_PENDING_HALT_BUG 0x10u   /* the next opcode fetch leaves PC where it is */

CORE_EXTERN_C_END

#endif /* EMU_SM83_SM83_H */
