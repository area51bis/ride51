/*
 * emu/z80/z80.h - The Z80 CPU core (06 §1-2, D-052 step 1).
 *
 * An interpreter of the Zilog Z80 (NMOS): every documented and undocumented
 * instruction, the undocumented flags (bits 3 and 5), MEMPTR (WZ) and Q,
 * interrupt modes 0/1/2, NMI, HALT and the refresh register.
 *
 * Time is counted in T-states per bus access, not per instruction: every
 * memory access, every internal cycle that leaves an address on the bus and
 * every I/O cycle happens at its own T-state, so a machine can delay each
 * one (the Spectrum's contention, 06 §2) and see writes at the T-state they
 * happen (lazy video).
 *
 * Memory is four 16 KB pages of direct host pointers. A page marked
 * `hooked` sends every access to Z80Bus.access first, at the T-state the
 * access starts: the machine may add wait states to `t` there (contention),
 * render its video up to then before a write, or watch the access (memory
 * breakpoints). Pages that are not hooked cost a pointer and a mask.
 *
 * The Z80 struct is public so a machine embeds it and its callbacks reach
 * `t` and the registers directly; it must not be copied after z80_init.
 * The owner rebases `t` (per frame) so it never wraps.
 *
 * Thread-safety: none; a CPU runs on its machine's emulation thread.
 */
#ifndef EMU_Z80_Z80_H
#define EMU_Z80_Z80_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define Z80_FLAG_C 0x01u
#define Z80_FLAG_N 0x02u
#define Z80_FLAG_P 0x04u   /* parity / overflow */
#define Z80_FLAG_X 0x08u   /* undocumented: bit 3 */
#define Z80_FLAG_H 0x10u
#define Z80_FLAG_Y 0x20u   /* undocumented: bit 5 */
#define Z80_FLAG_Z 0x40u
#define Z80_FLAG_S 0x80u

#define Z80_PAGE_SHIFT 14
#define Z80_PAGE_SIZE  (1u << Z80_PAGE_SHIFT)
#define Z80_PAGE_MASK  (Z80_PAGE_SIZE - 1u)
#define Z80_PAGE_COUNT 4

/* A register pair; `b.h` is the high register (A, B, D, H, ...). The hosts
 * in scope are little-endian (z80.c checks it). */
typedef union Z80Pair {
    uint16_t w;
    struct { uint8_t l, h; } b;
} Z80Pair;

typedef struct Z80Regs {
    Z80Pair af, bc, de, hl;
    Z80Pair ix, iy, sp, pc;
    Z80Pair wz;                    /* MEMPTR */
    Z80Pair af2, bc2, de2, hl2;    /* the alternate set */
    uint8_t i, r;                  /* r: bit 7 is kept, bits 0-6 count M1 cycles */
    uint8_t iff1, iff2, im;
    uint8_t q;                     /* F if the last instruction set the flags, else 0 */
    bool    halted;                /* PC stays on the HALT until an interrupt (the M1
                                    * cycles read the byte after it, as the chip) */
} Z80Regs;

typedef enum Z80Access {
    Z80_ACCESS_FETCH,      /* opcode fetch (M1), 4 T-states */
    Z80_ACCESS_READ,       /* memory read, 3 T-states */
    Z80_ACCESS_WRITE,      /* memory write, 3 T-states */
    Z80_ACCESS_INTERNAL    /* an internal T-state with this address on the bus */
} Z80Access;

typedef enum Z80MarkResult {
    Z80_MARK_RUN,          /* run the instruction at PC (or, if PC changed, look again) */
    Z80_MARK_STOP          /* stop before the instruction at PC */
} Z80MarkResult;

typedef enum Z80Stop {
    Z80_STOP_LIMIT,        /* `t` reached the limit */
    Z80_STOP_MARK,         /* a mark asked to stop, before the instruction at PC */
    Z80_STOP_REQUEST       /* z80_request_stop from a callback */
} Z80Stop;

typedef struct Z80 Z80;

/* The machine around the CPU. `access` is needed if any page is hooked;
 * the others may be NULL (ports then read FFh and ignore writes, the data
 * bus reads FFh on an interrupt, marks stop the CPU). */
typedef struct Z80Bus {
    void *user;
    /* An access to a hooked page, called when it starts (`t` before the
     * access's T-states); may add wait states to `t`. `value` is the byte
     * written (writes only). */
    void (*access)(void *user, Z80 *z, Z80Access kind, uint16_t address, uint8_t value);
    /* I/O cycles, called when they start; they may add wait states to `t`.
     * The CPU adds the cycle's 4 T-states after the call. */
    uint8_t (*in)(void *user, Z80 *z, uint16_t port);
    void    (*out)(void *user, Z80 *z, uint16_t port, uint8_t value);
    /* The data bus during an interrupt acknowledge (IM 0 and IM 2), and
     * in IM 0 for each further byte of a CALL nn or JP nn there. */
    uint8_t (*int_ack)(void *user, Z80 *z);
    /* Before an instruction at a marked address (z80_set_mark). */
    Z80MarkResult (*mark)(void *user, Z80 *z);
    /* After LD I,A changed I (the Spectrum's ULA snows while I points at
     * contended memory). */
    void (*i_written)(void *user, Z80 *z);
    /* After an RST n (at its handler; `address` is n): software interrupts
     * a debugger watches. */
    void (*rst)(void *user, Z80 *z, uint8_t address);
    /* An opcode fetch (M1) from a hooked page, after `access` (`t` still
     * the cycle's start): `opcode` is what memory gave, the result what
     * the CPU executes (the ZX81's ULA turns a character into a NOP). R
     * is not yet counted: the refresh's address is I and R. Also called
     * for the M1 cycles of a HALT (the result ignored). NULL: the byte
     * read. */
    uint8_t (*m1)(void *user, Z80 *z, uint16_t address, uint8_t opcode);
} Z80Bus;

typedef struct Z80Page {
    const uint8_t *read;   /* Z80_PAGE_SIZE bytes */
    uint8_t       *write;  /* NULL: writes are dropped (ROM) */
    bool           hooked;
} Z80Page;

struct Z80 {
    Z80Regs  r;
    uint32_t t;            /* T-states; the owner rebases it */
    uint32_t limit;        /* the current run ends when t reaches it */
    uint32_t interrupts;   /* INTs and NMIs taken (a debugger sees one came in) */
    uint32_t m1_end;       /* `t` when the last opcode fetch (M1) ended: an instruction
                            * ended with its M1 when it equals `t` (the 48K's late
                            * timings take /INT a T-state early then) */
    Z80Page  page[Z80_PAGE_COUNT];
    Z80Bus   bus;
    /* Private to the core. */
    uint8_t  pending;      /* Z80_PENDING_* bits: a reason to look before an instruction */
    uint8_t  last_q;       /* Q of the instruction before the current one */
    bool     skip_mark;
    bool     stop_requested;
    uint32_t mark_count;
    uint8_t  marks[65536 / 8];
};

/* Clears the CPU, takes the bus (copied) and resets it. Pages start
 * unmapped: map all four before running. */
void z80_init(Z80 *z, const Z80Bus *bus);

/* A /RESET: PC, I, R, IFF1/2 and IM to zero, HALT left; AF and SP to FFFFh
 * (what the NMOS Z80 shows after power on); other registers kept. */
void z80_reset(Z80 *z);

void z80_map(Z80 *z, unsigned page, const uint8_t *read, uint8_t *write, bool hooked);

/* Runs instructions while `t` < `limit` (the last one may end past it) or
 * until something stops it. Interrupts are looked at before each
 * instruction. While halted the CPU spends 4 T-states per M1 cycle, all
 * at once when the page of PC is not hooked. */
Z80Stop z80_run(Z80 *z, uint32_t limit);

/* From a callback during a run: the run ends after the current
 * instruction with Z80_STOP_REQUEST. */
void z80_request_stop(Z80 *z);

/* The /INT line (level). Accepted before an instruction when IFF1 is set,
 * not right after EI, and not between a prefix and its opcode. */
void z80_set_int(Z80 *z, bool asserted);

/* An edge on /NMI: taken before the next instruction. */
void z80_nmi(Z80 *z);

/* Marked addresses call Z80Bus.mark before their instruction runs
 * (breakpoints, ROM traps). Unmarked code costs one test per instruction
 * while any mark exists, nothing when none does. */
void z80_set_mark(Z80 *z, uint16_t address, bool marked);
void z80_clear_marks(Z80 *z);
bool z80_is_marked(const Z80 *z, uint16_t address);

/* The first instruction of the next run ignores the mark at PC (going on
 * from a stop at it). */
void z80_skip_mark(Z80 *z);

/* Pending reasons to stop before an instruction (internal, in `pending`). */
#define Z80_PENDING_INT   0x01u   /* /INT asserted */
#define Z80_PENDING_NMI   0x02u   /* an NMI edge */
#define Z80_PENDING_EI    0x04u   /* the last instruction was EI: no interrupt now */
#define Z80_PENDING_LDAIR 0x08u   /* the last instruction was LD A,I or LD A,R */

CORE_EXTERN_C_END

#endif /* EMU_Z80_Z80_H */
