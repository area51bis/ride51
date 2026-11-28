/*
 * emu/x86/x86_internal.h - Internals shared by the files of the x86 core.
 *
 * Execution model (07 §2, D-012): instructions are decoded once into uops
 * (X86Uop): the handler specialized for the opcode, its operand size and
 * whether its operand is in memory, plus pointers to the registers of its
 * address. Uops are grouped into blocks that run from an entry point to the
 * next control transfer (x86_cache.c). The run loop finds the block at
 * CS:EIP and calls its handlers one after another: no fetching, no decoding
 * and no dispatch on operand sizes while a program runs. Pages holding
 * decoded code are write-protected in the memory map, so writing to them
 * drops the blocks they hold.
 *
 * Exceptions: a fault longjmps back to x86_cpu_run, which restores EIP and
 * ESP to the start of the instruction and enters the exception, so every
 * instruction is restartable as on the real CPU. Instructions therefore
 * write registers only after their last memory access that can fault.
 *
 * Assumes a little-endian host (every supported host is, core/defs.h).
 */
#ifndef EMU_X86_X86_INTERNAL_H
#define EMU_X86_X86_INTERNAL_H

#include "emu/x86/x86_cpu.h"
#include "emu/x86/x86_decode.h"
#include "emu/x86/x86_model.h"

#include <setjmp.h>
#include <string.h>

/* Exception vectors. */
enum {
    X86_EXC_DE = 0, X86_EXC_DB = 1, X86_EXC_BP = 3, X86_EXC_OF = 4, X86_EXC_BR = 5,
    X86_EXC_UD = 6, X86_EXC_NM = 7, X86_EXC_DF = 8, X86_EXC_TS = 10, X86_EXC_NP = 11,
    X86_EXC_SS = 12, X86_EXC_GP = 13, X86_EXC_PF = 14, X86_EXC_MF = 16, X86_EXC_AC = 17
};

/* What the CPU runs in (from CR0.PE and EFLAGS.VM, x86_mode_update). */
enum { X86_MODE_REAL, X86_MODE_PROTECTED, X86_MODE_V86 };

/* X86InterruptKind (x86_cpu.h): external interrupts and exceptions also
 * set EXT in the error codes of faults raised while they are delivered. */

/* Offsets a segment register accepts, for reads and for writes: from `lo`
 * to `lo + span`. Derived from its descriptor cache and the mode
 * (x86_segment_update), so one comparison covers the limit, expand-down
 * segments, the access rights and null selectors (span -1: none). An
 * offset below `lo` wraps above any span. */
typedef struct X86Range {
    uint32_t read_lo;
    uint32_t write_lo;
    int64_t  read_span;
    int64_t  write_span;
} X86Range;

/* True if [offset, offset + size) is inside the range from `lo`. */
CORE_FORCE_INLINE bool x86_range_holds(uint32_t lo, int64_t span, uint32_t offset, unsigned size)
{
    return (int64_t)(uint32_t)(offset - lo) + (int64_t)(size - 1) <= span;
}

/* Operations whose flags are computed when asked (lazy flags). */
enum {
    X86_LAZY_NONE,   /* the arithmetic flags are in eflags */
    X86_LAZY_ADD, X86_LAZY_ADC, X86_LAZY_SUB, X86_LAZY_SBB, X86_LAZY_LOGIC,
    X86_LAZY_INC, X86_LAZY_DEC, X86_LAZY_SHL, X86_LAZY_SHR, X86_LAZY_SAR
};

#define X86_ARITH_FLAGS (X86_FLAG_CF | X86_FLAG_PF | X86_FLAG_AF | X86_FLAG_ZF | \
                         X86_FLAG_SF | X86_FLAG_OF)

typedef struct X86Lazy {
    uint32_t op1, op2, result;   /* result already masked to the width */
    uint8_t  op;                 /* X86_LAZY_* */
    uint8_t  size;               /* 1, 2 or 4 */
    uint8_t  carry_in;           /* ADC and SBB */
} X86Lazy;

/* ---- Decoded instructions ------------------------------------------------ */

typedef struct X86Uop X86Uop;
typedef void (*X86Handler)(X86Cpu *c, const X86Uop *u);

enum {
    X86_UOP_MEM    = 0x01,   /* the r/m operand is in memory */
    X86_UOP_OP32   = 0x02,
    X86_UOP_ADDR32 = 0x04,
    X86_UOP_REP    = 0x08,
    X86_UOP_REPNE  = 0x10,
    X86_UOP_END    = 0x20,   /* may transfer control: the block ends here */
    X86_UOP_JUMP   = 0x40    /* always transfers control (empties the prefetch queue) */
};

struct X86Uop {
    X86Handler      fn;
    const uint32_t *base;     /* register of the address, or a register holding 0 */
    const uint32_t *index;
    uint32_t        disp;     /* displacement; the offset of A0-A3 */
    uint32_t        imm;      /* sign-extended (Ix, Jb) and masked to the operand size */
    uint32_t        amask;    /* 0xFFFF or 0xFFFFFFFF, by address size */
    uint16_t        imm2;     /* selector of a far pointer, ENTER's level */
    uint16_t        op;
    uint8_t         length;
    uint8_t         cycles;   /* of the register or memory form */
    uint8_t         reg, rm, scale, seg;
    uint8_t         size;     /* operand size: 1, 2 or 4 */
    uint8_t         flags;    /* X86_UOP_* */
};

typedef struct X86Block X86Block;
struct X86Block {
    uint32_t  phys;           /* physical address of the first instruction */
    uint32_t  bytes;          /* of code covered */
    uint32_t  pages[2];       /* the page of phys, and the next one if crossed */
    X86Block *page_next[2];   /* lists of blocks per page */
    X86Block *hash_next;
    X86Block *next[2];        /* blocks that followed this one */
    uint32_t  next_linear[2]; /* their linear addresses */
    uint32_t  chain_key;      /* the CPU's chain_key when they were chained */
    uint32_t  generation;     /* of the cache when built (a flush makes a new one) */
    uint16_t  count;
    bool      code32;
    bool      alive;
    bool      breakpoint;     /* its first instruction has one (no other may) */
    X86Uop    uops[];
};

/* Fills `u` from a decoded instruction (x86_exec.c). */
void x86_uop_build(X86Cpu *c, const X86Insn *in, X86Uop *u);

/* A uop that raises `vector` when executed (undecodable bytes). */
void x86_uop_fault(X86Uop *u, unsigned vector);

/* Fills `u` from the instruction at the start of `bytes`; undecodable bytes
 * make a uop that raises #GP (x86_cache.c). */
void x86_uop_decode(X86Cpu *c, const uint8_t *bytes, size_t avail, bool code32, X86Uop *u);

/* Copies the instruction at `linear` into `bytes` (up to `room` bytes, the
 * first `known` already there): the bytes to the end of its page, then
 * those of the next page only if the instruction needs them, as fetching
 * them may fault. Returns how many there are (x86_cache.c). */
size_t x86_fetch_insn(X86Cpu *c, uint32_t linear, size_t room, uint8_t *bytes, size_t known,
                      bool code32);

/* The block of code at CS:EIP (x86_cache.c). Code that cannot be cached
 * (outside RAM and ROM, or a block running past the CS limit) comes as
 * c->single_block, one instruction decoded each time. */
X86Block *x86_cache_lookup(X86Cpu *c);

typedef struct X86Cache X86Cache;

/* The cache's generation: blocks of older generations are gone. */
uint32_t x86_cache_generation(const X86Cache *cache);

X86Cache *x86_cache_create(X86Cpu *c);
void      x86_cache_destroy(X86Cache *cache);
void      x86_cache_flush(X86Cache *cache);

/* A write to a page holding decoded code (the memory map's observer). */
void      x86_cache_written(X86Cache *cache, uint32_t address, uint32_t size);

/* Drops the decoded code of a page (a breakpoint there changed). */
void      x86_cache_drop_page(X86Cache *cache, uint32_t page);

/* The A20 gate changed: drops what depended on the old address wrap. */
void      x86_cache_a20_changed(X86Cache *cache);
const X86CacheStats *x86_cache_stats(const X86Cache *cache);

/* ---- CPU ---------------------------------------------------------------- */

/* An execution breakpoint is at `phys` (x86_cpu.c). */
bool x86_is_breakpoint(const X86Cpu *c, uint32_t phys);

/* ---- TLB (x86_paging.c) ------------------------------------------------ */

/* Every linear access goes through a TLB of the current privilege (07 §2):
 * an entry maps a linear page to its physical page and, for RAM and ROM,
 * to host memory. Without paging it maps a page to itself (A20 applied);
 * with paging it holds what the page directory and table allowed. The
 * fast tags say whether an access may go straight to host memory; the
 * others, whether the translation allows it (the slow path then goes
 * through the memory map: devices, code pages). Tags hold a page address,
 * or X86_TLB_NONE, which no address matches. */
#define X86_TLB_BITS 10
#define X86_TLB_SIZE (1u << X86_TLB_BITS)
#define X86_TLB_NONE 1u

typedef struct X86TlbEntry {
    uint32_t  read_fast;    /* linear page read at addend + linear */
    uint32_t  write_fast;   /* linear page written there */
    uintptr_t addend;
    uint32_t  read_tag;     /* linear page the translation lets read */
    uint32_t  write_tag;    /* and write (the dirty bit already set) */
    uint32_t  phys;         /* physical address of the page */
} X86TlbEntry;

/* The TLBs: level 0-2 (supervisor), level 3 (user, also V86 mode), and
 * level 3 checking alignment (a 486 with CR0.AM and EFLAGS.AC): its
 * entries never get fast tags, so every access takes the slow path, which
 * checks (x86_paging.c); the fast path of the others is unchanged. */
enum { X86_TLB_SUPERVISOR, X86_TLB_USER, X86_TLB_ALIGNED, X86_TLB_COUNT };

/* Prefetch queue (07 §2): the bytes ahead of the running instruction are
 * already in the CPU, so a write to them is not seen until the queue is
 * used up or a jump empties it. Blocks of decoded code model this for
 * free (they hold the old code); only a write into the bytes right ahead
 * needs the queue copied (x86_queue_capture). */
#define X86_QUEUE_MAX   32   /* 16 on the 386, 32 on the 486 */

struct X86Cpu {
    X86State    s;
    X86Lazy     lazy;
    X86Range    range[X86_SEG_COUNT];
    uint8_t     mode;            /* X86_MODE_* */
    uint8_t     cpl;             /* current privilege level */
    uint32_t    zero;            /* a register that holds 0 (uop addresses without base) */
    int64_t     budget;          /* cycles left in this run */
    int64_t     run_cycles;      /* the budget the run started with (minus cuts) */
    bool        event;           /* stop after the current instruction and look around */
    bool        intr;            /* INTR line */
    bool        halted;
    bool        inhibit;         /* no interrupt before the next instruction (STI, MOV SS) */
    bool        stale;           /* the running block was dropped (code written) */
    X86StopReason stop;
    uint32_t    start_eip;       /* of the instruction being executed */
    uint32_t    start_esp;
    X86TlbEntry *tlb;            /* of the current privilege, one of tlbs */
    /* The TLB's generation (a flush makes a new one) and whether it is the
     * user one: chained blocks stay right while it is the same. */
    uint32_t    chain_key;
    uint32_t    a20_mask;
    bool        paging;          /* CR0.PG */
    uint32_t    page_count;      /* of the memory map; its tables, copied for speed: */
    uint8_t   **read_pages;
    uint8_t   **write_pages;
    uint8_t   **protected_pages;  /* write pointers of pages holding decoded code */
    uint8_t   **code_bits;        /* per page: bitmap of its decoded bytes (x86_cache.c) */
    X86TlbEntry *tlbs[X86_TLB_COUNT];
    /* per physical page and TLB: the entry that writes it straight (index
     * + 1), 0 for none, X86_TLB_ALIASED when there may be several */
    uint16_t   *write_slot[X86_TLB_COUNT];
    X86MemMap  *mem;
    X86Host     host;
    X86Cache   *cache;
    /* Where a block stopped before its end (budget, event): it goes on there. */
    const X86Uop *resume;
    const X86Uop *resume_end;
    X86Block   *resume_block;
    uint32_t    resume_linear;
    X86Block   *single_block;    /* one uncached instruction */
    bool        running;         /* inside x86_cpu_run */
    bool        queue_active;    /* instructions come from queue_bytes */
    uint8_t     queue_size;      /* bytes the CPU model prefetches */
    uint32_t    queue_linear;    /* linear address of queue_bytes[0] */
    uint32_t    queue_next;      /* where the next instruction from the queue starts */
    uint8_t     queue_bytes[X86_QUEUE_MAX];
    uint64_t    cycles;
    uint32_t    trap_first, trap_last;
    uint8_t     delivering;      /* X86_DELIVERING_*: what is being entered (double faults) */
    bool        fpu_present;     /* a 387, beside the CPU or inside it */
    bool        fpu_wanted;      /* x86_cpu_set_fpu: one beside a 386 */
    const X86ModelInfo *model;   /* x86_cpu_set_model */
    uint8_t     last_vector;     /* the last interrupt entered, and its X86InterruptKind */
    uint8_t     last_kind;
    uint8_t     fault_vector;
    uint32_t    fault_error;     /* its error code */
    X86Decoder  decoder;
    jmp_buf     fault_jump;
    /* debugging (cold: kept out of the hot fields above) */
    uint32_t   *breaks;          /* execution breakpoints, sorted physical addresses */
    size_t      break_count;
    uint32_t    break_skip;      /* the one not to stop at once (going on from it) */
    bool        break_skipping;
    X86Watch   *watches;         /* x86_cpu_set_watches */
    size_t      watch_count;
    bool        watch_ports;     /* some are of ports */
    uint8_t     watch_vectors[32];   /* bitmap of the vectors watched */
    bool        watching_vectors;
    bool        watching_mode;   /* some watch the code becoming 32-bit */
    uint16_t    mode_cs;         /* the CS they saw last */
    uint32_t    int_skip;        /* an INT not to stop at once (going on from it) */
    bool        int_skipping;
    bool        watch_met;       /* the last run's: */
    size_t      watch_index;
    uint32_t    watch_where;
    bool        watch_write;
    uint64_t    interrupts;      /* hardware interrupts delivered */
};

/* A watch (x86_cpu.c): a port read or written, a software interrupt about to be entered
 * (true: stop before it; EIP back at its instruction), a hardware one or an exception
 * entered. */
void x86_port_watched(X86Cpu *c, uint32_t port, unsigned size, bool write);
bool x86_soft_interrupt_watched(X86Cpu *c, unsigned vector);
void x86_interrupt_entered(X86Cpu *c, unsigned vector);
/* CS was loaded (a far transfer, a task, a service): a MODE watch is met when it is another
 * selector than the last, of 32-bit code. */
void x86_code_entered(X86Cpu *c);

/* Recomputes c->event from what can need it. */
CORE_INLINE void x86_event_update(X86Cpu *c)
{
    c->event = c->intr || c->halted || c->inhibit || c->stale || c->stop != X86_STOP_NONE;
}

/* True if `b` fits in the code segment from EIP. */
CORE_FORCE_INLINE bool x86_block_fits(const X86Cpu *c, const X86Block *b)
{
    const X86Segment *cs = &c->s.seg[X86_CS];
    return c->s.eip <= cs->limit && b->bytes - 1 <= cs->limit - c->s.eip &&
           b->code32 == ((cs->attr & X86_SEG_ATTR_BIG) != 0);
}

extern const uint8_t x86_parity[256];

/* ---- Registers --------------------------------------------------------- */

/* Registers are read and written 32 bits at a time, also for 8 and 16-bit
 * operands, so a read after a write always takes the value straight from
 * the host's store buffer (a narrow store followed by a wider load stalls
 * many cycles on x86 hosts). */
CORE_FORCE_INLINE uint32_t x86_reg_get(const X86Cpu *c, unsigned r, unsigned size)
{
    switch (size) {
    case 1:  return (c->s.regs[r & 3] >> ((r >> 2) * 8)) & 0xFF;
    case 2:  return c->s.regs[r] & 0xFFFF;
    default: return c->s.regs[r];
    }
}

CORE_FORCE_INLINE void x86_reg_set(X86Cpu *c, unsigned r, unsigned size, uint32_t v)
{
    switch (size) {
    case 1: {
        unsigned shift = (r >> 2) * 8;
        c->s.regs[r & 3] = (c->s.regs[r & 3] & ~(0xFFu << shift)) | ((v & 0xFF) << shift);
        break;
    }
    case 2:  c->s.regs[r] = (c->s.regs[r] & 0xFFFF0000u) | (v & 0xFFFF); break;
    default: c->s.regs[r] = v; break;
    }
}

/* AL and AH, by name. */
CORE_FORCE_INLINE uint8_t x86_al(const X86Cpu *c)
{
    return (uint8_t)c->s.regs[X86_EAX];
}

CORE_FORCE_INLINE uint8_t x86_ah(const X86Cpu *c)
{
    return (uint8_t)(c->s.regs[X86_EAX] >> 8);
}

CORE_FORCE_INLINE uint32_t x86_mask(unsigned size)
{
    return size == 4 ? 0xFFFFFFFFu : (1u << (size * 8)) - 1;
}

CORE_FORCE_INLINE uint32_t x86_sign(unsigned size)
{
    return 1u << (size * 8 - 1);
}

CORE_FORCE_INLINE uint32_t x86_sext(uint32_t v, unsigned size)
{
    switch (size) {
    case 1:  return (uint32_t)(int32_t)(int8_t)v;
    case 2:  return (uint32_t)(int32_t)(int16_t)v;
    default: return v;
    }
}

/* ---- Lazy flags ---------------------------------------------------------- */

CORE_FORCE_INLINE void x86_lazy_set(X86Cpu *c, unsigned op, unsigned size, uint32_t op1,
                                    uint32_t op2, uint32_t result)
{
    c->lazy.op = (uint8_t)op;
    c->lazy.size = (uint8_t)size;
    c->lazy.op1 = op1;
    c->lazy.op2 = op2;
    c->lazy.result = result;
}

bool x86_flag_cf(const X86Cpu *c);
bool x86_flag_of(const X86Cpu *c);
bool x86_flag_af(const X86Cpu *c);

CORE_INLINE bool x86_flag_zf(const X86Cpu *c)
{
    return c->lazy.op == X86_LAZY_NONE ? (c->s.eflags & X86_FLAG_ZF) != 0
                                       : c->lazy.result == 0;
}

CORE_INLINE bool x86_flag_sf(const X86Cpu *c)
{
    return c->lazy.op == X86_LAZY_NONE ? (c->s.eflags & X86_FLAG_SF) != 0
                                       : (c->lazy.result & x86_sign(c->lazy.size)) != 0;
}

CORE_INLINE bool x86_flag_pf(const X86Cpu *c)
{
    return c->lazy.op == X86_LAZY_NONE ? (c->s.eflags & X86_FLAG_PF) != 0
                                       : x86_parity[c->lazy.result & 0xFF] != 0;
}

/* Writes the lazy flags into eflags; afterwards eflags is exact. */
void x86_flags_sync(X86Cpu *c);

/* EFLAGS as an instruction sees it (PUSHF). */
uint32_t x86_flags_get(X86Cpu *c);

/* Sets the flags in `mask` from `value` (POPF, SAHF, IRET). */
void x86_flags_set(X86Cpu *c, uint32_t value, uint32_t mask);

/* Condition `cc` of Jcc/SETcc (0 = O ... 15 = G) in general. */
bool x86_condition_slow(const X86Cpu *c, unsigned cc);

/* Condition `cc`; after a compare or a logical operation (most conditional
 * jumps) it is read from the operands directly. */
CORE_FORCE_INLINE bool x86_condition(const X86Cpu *c, unsigned cc)
{
    const X86Lazy *l = &c->lazy;
    bool r;
    if (CORE_LIKELY(l->op == X86_LAZY_SUB)) {
        int32_t a = (int32_t)x86_sext(l->op1, l->size);
        int32_t b = (int32_t)x86_sext(l->op2, l->size);
        switch (cc >> 1) {
        case 1:  r = l->op1 < l->op2; break;
        case 2:  r = l->result == 0; break;
        case 3:  r = l->op1 <= l->op2; break;
        case 6:  r = a < b; break;
        case 7:  r = a <= b; break;
        default: return x86_condition_slow(c, cc);
        }
        return r != (cc & 1);
    }
    if (l->op == X86_LAZY_LOGIC) {
        bool zf = l->result == 0;
        bool sf = (l->result & x86_sign(l->size)) != 0;
        switch (cc >> 1) {
        case 0:  r = false; break;
        case 1:  r = false; break;
        case 2:  r = zf; break;
        case 3:  r = zf; break;
        case 4:  r = sf; break;
        case 6:  r = sf; break;
        case 7:  r = zf || sf; break;
        default: return x86_condition_slow(c, cc);
        }
        return r != (cc & 1);
    }
    return x86_condition_slow(c, cc);
}

/* ---- Exceptions ------------------------------------------------------- */

/* What is being entered when a fault comes (the 386's double fault rules:
 * a contributory fault while entering a contributory one, or a page fault
 * or contributory fault while entering a page fault, is a double fault; a
 * fault while entering a double fault shuts the CPU down). */
enum {
    X86_DELIVERING_NONE, X86_DELIVERING_BENIGN, X86_DELIVERING_CONTRIBUTORY,
    X86_DELIVERING_PAGE, X86_DELIVERING_DOUBLE
};

/* A fault: `vector` with error code 0, or `error`. The instruction is
 * restarted from its first byte after the exception's handler. */
CORE_NORETURN void x86_fault(X86Cpu *c, unsigned vector);
CORE_NORETURN void x86_fault_code(X86Cpu *c, unsigned vector, uint32_t error);

/* Stops the CPU before the current instruction with X86_STOP_UNSUPPORTED:
 * it needs something not emulated yet. */
CORE_NORETURN void x86_stop_unsupported(X86Cpu *c);

/* Enters interrupt `vector` (X86_INT_* `kind`), returning to `return_eip`;
 * `error` is pushed for exceptions that have one in protected mode
 * (x86_protect.c). */
void x86_interrupt(X86Cpu *c, unsigned vector, uint32_t return_eip, unsigned kind,
                   uint32_t error);

/* ---- Memory ------------------------------------------------------------ */

#define X86_TLB_ALIASED 0xFFFFu

CORE_FORCE_INLINE X86TlbEntry *x86_tlb_entry(X86TlbEntry *tlb, uint32_t linear)
{
    return &tlb[(linear >> X86_PAGE_SHIFT) & (X86_TLB_SIZE - 1)];
}

/* The host address of `linear` for a read (write) at the current
 * privilege, or NULL when the access must take the slow path (a TLB miss,
 * a device, a protected code page). */
CORE_FORCE_INLINE uint8_t *x86_page_read(const X86Cpu *c, uint32_t linear)
{
    const X86TlbEntry *e = x86_tlb_entry(c->tlb, linear);
    if (CORE_LIKELY(e->read_fast == (linear & ~X86_PAGE_MASK))) {
        return (uint8_t *)(e->addend + linear);
    }
    return NULL;
}

CORE_FORCE_INLINE uint8_t *x86_page_write(const X86Cpu *c, uint32_t linear)
{
    const X86TlbEntry *e = x86_tlb_entry(c->tlb, linear);
    if (CORE_LIKELY(e->write_fast == (linear & ~X86_PAGE_MASK))) {
        return (uint8_t *)(e->addend + linear);
    }
    return NULL;
}

/* Access kinds of x86_translate. */
enum { X86_ACCESS_READ, X86_ACCESS_WRITE };

/* The physical address of `linear` for an access at the current privilege,
 * through the TLB (filled on a miss); a page fault when the page tables
 * refuse it. */
uint32_t x86_translate(X86Cpu *c, uint32_t linear, unsigned access);

/* x86_code_phys when the TLB misses: a fetch from CS:EIP that may fault
 * restarts at CS:EIP. */
uint32_t x86_code_phys_miss(X86Cpu *c, uint32_t linear);

/* The physical address of the code at `linear` (CS:EIP): a fetch at the
 * current privilege (it may page fault). */
CORE_FORCE_INLINE uint32_t x86_code_phys(X86Cpu *c, uint32_t linear)
{
    const X86TlbEntry *e = x86_tlb_entry(c->tlb, linear);
    if (CORE_LIKELY(e->read_tag == (linear & ~X86_PAGE_MASK))) {
        return e->phys | (linear & X86_PAGE_MASK);
    }
    return x86_code_phys_miss(c, linear);
}

/* Translates without faulting and without touching the page tables
 * (debuggers, services written in C): false when the page is not present. */
bool x86_probe(const X86Cpu *c, uint32_t linear, uint32_t *phys);

/* Selects the TLB of the current privilege level (and alignment checks:
 * CR0.AM and EFLAGS.AC, which only a 486 lets software set). */
CORE_FORCE_INLINE void x86_tlb_select(X86Cpu *c)
{
    unsigned which = c->cpl != 3 ? X86_TLB_SUPERVISOR
                     : (c->s.cr[0] & X86_CR0_AM) && (c->s.eflags & X86_FLAG_AC) ? X86_TLB_ALIGNED
                                                                                 : X86_TLB_USER;
    c->tlb = c->tlbs[which];
    c->chain_key = (c->chain_key & ~3u) | which;
}

/* Forgets every translation (CR3 written, paging or A20 switched). */
void x86_tlb_flush(X86Cpu *c);

/* The memory map took the write pointer of physical page `page` away
 * (decoded code there): no entry may write it straight any longer. */
void x86_tlb_protected(X86Cpu *c, uint32_t page);

/* The TLBs of a new CPU, and their end (x86_cpu.c). */
void x86_paging_init(X86Cpu *c);
void x86_paging_fini(X86Cpu *c);

/* Supervisor accesses (descriptor tables, the TSS, the IDT, a level 0
 * stack), whatever the current privilege. */
uint32_t x86_system_read(X86Cpu *c, uint32_t linear, unsigned size);
void     x86_system_write(X86Cpu *c, uint32_t linear, unsigned size, uint32_t v);

/* MOV CR3. */
void x86_write_cr3(X86Cpu *c, uint32_t value);

/* A write of [linear, linear + size) while running reaches the bytes ahead
 * of the instruction: keeps their old values in the prefetch queue
 * (x86_cpu.c). Writes there always take the slow path, since the pages of
 * decoded code (and of the bytes the queue may hold past a block) are
 * protected. */
void x86_queue_capture(X86Cpu *c);

/* True if bytes [offset, offset + size) of a page (1-4, within it) are
 * decoded code in `bits`, the page's bitmap (NULL: none). */
CORE_FORCE_INLINE bool x86_code_bits_hit(const uint8_t *bits, uint32_t offset, unsigned size)
{
    uint32_t last = offset + size - 1, word;
    if (bits == NULL) {
        return false;
    }
    word = bits[offset >> 3];
    if ((last >> 3) != (offset >> 3)) {
        word |= (uint32_t)bits[last >> 3] << 8;
    }
    return (word & (((1u << size) - 1) << (offset & 7))) != 0;
}

/* A write to a page whose decoded code it does not touch, nor the bytes
 * ahead of the instruction (the prefetch queue): done in place. The common
 * case of a program's data in the page of its code. */
CORE_FORCE_INLINE bool x86_write_next_to_code(X86Cpu *c, uint32_t linear, unsigned size,
                                              uint32_t v)
{
    const X86TlbEntry *e = x86_tlb_entry(c->tlb, linear);
    uint32_t phys = e->phys | (linear & X86_PAGE_MASK);
    uint32_t page = phys >> X86_PAGE_SHIFT, offset = phys & X86_PAGE_MASK;
    uint32_t next = c->s.seg[X86_CS].base + c->s.eip;
    uint8_t *p;
    if (e->write_tag != (linear & ~X86_PAGE_MASK) || c->tlb == c->tlbs[X86_TLB_ALIGNED] ||
        page >= c->page_count ||
        (p = c->protected_pages[page]) == NULL ||
        x86_code_bits_hit(c->code_bits[page], offset, size) ||
        linear - next < c->queue_size || next - linear < size) {
        return false;
    }
    p += offset;
    switch (size) {
    case 1:  *p = (uint8_t)v; break;
    case 2:  { uint16_t w = (uint16_t)v; memcpy(p, &w, 2); break; }
    default: memcpy(p, &v, 4); break;
    }
    return true;
}

/* Linear reads and writes of 1, 2 or 4 bytes at the current privilege,
 * without segment checks. An access that crosses a page or misses the
 * fast path is translated (it may page fault, both pages before any byte
 * is written) and goes byte by byte through the memory map. */
uint32_t x86_linear_read_slow(X86Cpu *c, uint32_t linear, unsigned size);
void     x86_linear_write_slow(X86Cpu *c, uint32_t linear, unsigned size, uint32_t v);

/* The fast tags are compared with the page of the access's last byte: an
 * entry only holds pages of its own index, so one comparison also tells
 * that the access stays in its page. */
CORE_FORCE_INLINE uint32_t x86_linear_read(X86Cpu *c, uint32_t linear, unsigned size)
{
    const X86TlbEntry *e = x86_tlb_entry(c->tlb, linear);
    if (CORE_LIKELY(e->read_fast == ((linear + size - 1) & ~X86_PAGE_MASK))) {
        const uint8_t *p = (const uint8_t *)(e->addend + linear);
        switch (size) {
        case 1: return *p;
        case 2: { uint16_t v; memcpy(&v, p, 2); return v; }
        default: { uint32_t v; memcpy(&v, p, 4); return v; }
        }
    }
    return x86_linear_read_slow(c, linear, size);
}

CORE_FORCE_INLINE void x86_linear_write(X86Cpu *c, uint32_t linear, unsigned size, uint32_t v)
{
    const X86TlbEntry *e = x86_tlb_entry(c->tlb, linear);
    if (CORE_LIKELY(e->write_fast == ((linear + size - 1) & ~X86_PAGE_MASK))) {
        uint8_t *p = (uint8_t *)(e->addend + linear);
        switch (size) {
        case 1: *p = (uint8_t)v; return;
        case 2: { uint16_t w = (uint16_t)v; memcpy(p, &w, 2); return; }
        default: memcpy(p, &v, 4); return;
        }
    }
    if ((linear & X86_PAGE_MASK) <= X86_PAGE_SIZE - size &&
        x86_write_next_to_code(c, linear, size, v)) {
        return;
    }
    x86_linear_write_slow(c, linear, size, v);
}

/* #SS(0) for the stack segment, #GP(0) for the others (x86_protect.c). */
CORE_NORETURN void x86_segment_fault(X86Cpu *c, unsigned seg);

/* Faults unless [offset, offset + size) may be read (written) through
 * segment `seg`. */
CORE_FORCE_INLINE void x86_check_read(X86Cpu *c, unsigned seg, uint32_t offset, unsigned size)
{
    const X86Range *r = &c->range[seg];
    if (CORE_UNLIKELY(!x86_range_holds(r->read_lo, r->read_span, offset, size))) {
        x86_segment_fault(c, seg);
    }
}

CORE_FORCE_INLINE void x86_check_write(X86Cpu *c, unsigned seg, uint32_t offset, unsigned size)
{
    const X86Range *r = &c->range[seg];
    if (CORE_UNLIKELY(!x86_range_holds(r->write_lo, r->write_span, offset, size))) {
        x86_segment_fault(c, seg);
    }
}

CORE_FORCE_INLINE uint32_t x86_read(X86Cpu *c, unsigned seg, uint32_t offset, unsigned size)
{
    x86_check_read(c, seg, offset, size);
    return x86_linear_read(c, c->s.seg[seg].base + offset, size);
}

CORE_FORCE_INLINE void x86_write(X86Cpu *c, unsigned seg, uint32_t offset, unsigned size,
                                 uint32_t v)
{
    x86_check_write(c, seg, offset, size);
    x86_linear_write(c, c->s.seg[seg].base + offset, size, v);
}

/* ---- Stack ------------------------------------------------------------- */

CORE_FORCE_INLINE bool x86_stack32(const X86Cpu *c)
{
    return (c->s.seg[X86_SS].attr & X86_SEG_ATTR_BIG) != 0;
}

CORE_FORCE_INLINE void x86_push(X86Cpu *c, unsigned size, uint32_t v)
{
    if (x86_stack32(c)) {
        uint32_t sp = c->s.regs[X86_ESP] - size;
        x86_write(c, X86_SS, sp, size, v);
        c->s.regs[X86_ESP] = sp;
    } else {
        uint32_t sp = (c->s.regs[X86_ESP] - size) & 0xFFFF;
        x86_write(c, X86_SS, sp, size, v);
        x86_reg_set(c, X86_ESP, 2, sp);
    }
}

/* Reads the value `depth` bytes above the top of the stack. */
CORE_FORCE_INLINE uint32_t x86_stack_peek(X86Cpu *c, unsigned depth, unsigned size)
{
    uint32_t sp = c->s.regs[X86_ESP] + depth;
    return x86_read(c, X86_SS, x86_stack32(c) ? sp : sp & 0xFFFF, size);
}

CORE_FORCE_INLINE void x86_stack_drop(X86Cpu *c, uint32_t bytes)
{
    if (x86_stack32(c)) {
        c->s.regs[X86_ESP] += bytes;
    } else {
        x86_reg_set(c, X86_ESP, 2, c->s.regs[X86_ESP] + bytes);
    }
}

CORE_FORCE_INLINE uint32_t x86_pop(X86Cpu *c, unsigned size)
{
    uint32_t v = x86_stack_peek(c, 0, size);
    x86_stack_drop(c, size);
    return v;
}

/* ---- Descriptors (x86_protect.c; used by x86_task.c too) --------------- */

/* Descriptor attributes, as X86Segment.attr keeps them (bits 40-55). */
#define X86_ATTR_WRITABLE    0x0002u   /* data */
#define X86_ATTR_READABLE    0x0002u   /* code */
#define X86_ATTR_EXPAND_DOWN 0x0004u   /* data */
#define X86_ATTR_CONFORMING  0x0004u   /* code */
#define X86_ATTR_CODE        0x0008u
#define X86_ATTR_S           0x0010u   /* code or data, not a system descriptor */
#define X86_ATTR_P           0x0080u
#define X86_ATTR_DPL(a)      (((a) >> 5) & 3u)
#define X86_ATTR_TYPE(a)     ((a) & 0x1Fu)   /* S and the type: system types are 0-15 */

/* System descriptor types; gates and TSSs have bit 3 in their 32-bit forms. */
enum {
    X86_TYPE_TSS16 = 0x1, X86_TYPE_LDT = 0x2, X86_TYPE_TSS16_BUSY = 0x3, X86_TYPE_CALL16 = 0x4,
    X86_TYPE_TASK = 0x5, X86_TYPE_INT16 = 0x6, X86_TYPE_TRAP16 = 0x7, X86_TYPE_TSS32 = 0x9,
    X86_TYPE_TSS32_BUSY = 0xB, X86_TYPE_CALL32 = 0xC, X86_TYPE_INT32 = 0xE, X86_TYPE_TRAP32 = 0xF
};
#define X86_TYPE_32BIT 0x8u
#define X86_TYPE_BUSY  0x2u   /* in a TSS's type */

CORE_INLINE bool x86_attr_writable_data(unsigned a)
{
    return (a & (X86_ATTR_S | X86_ATTR_CODE | X86_ATTR_WRITABLE)) ==
           (X86_ATTR_S | X86_ATTR_WRITABLE);
}

CORE_INLINE bool x86_attr_conforming_code(unsigned a)
{
    return (a & (X86_ATTR_S | X86_ATTR_CODE | X86_ATTR_CONFORMING)) ==
           (X86_ATTR_S | X86_ATTR_CODE | X86_ATTR_CONFORMING);
}

/* A descriptor and where it is (to set its accessed and busy bits). */
typedef struct X86Desc {
    uint32_t lo, hi;
    uint32_t at;
} X86Desc;

CORE_INLINE uint32_t x86_desc_base(const X86Desc *d)
{
    return (d->lo >> 16) | ((d->hi & 0xFFu) << 16) | (d->hi & 0xFF000000u);
}

CORE_INLINE uint32_t x86_desc_limit(const X86Desc *d)
{
    uint32_t limit = (d->lo & 0xFFFFu) | (d->hi & 0xF0000u);
    return (d->hi & 0x800000u) ? (limit << 12) | 0xFFFu : limit;
}

CORE_INLINE unsigned x86_desc_attr(const X86Desc *d)
{
    return (d->hi >> 8) & 0xF0FFu;
}

CORE_INLINE bool x86_selector_null(uint16_t selector)
{
    return (selector & 0xFFFCu) == 0;
}

/* The error code that names a selector. */
CORE_INLINE uint32_t x86_selector_error(uint16_t selector, uint32_t ext)
{
    return (selector & 0xFFFCu) | ext;
}

/* Reads the descriptor `selector` points to in the GDT or LDT; false when
 * it is beyond its table or the LDT is unusable. x86_desc_fetch faults
 * `vector` with the selector's error code instead. */
bool x86_desc_read(X86Cpu *c, uint16_t selector, X86Desc *d);
void x86_desc_fetch(X86Cpu *c, uint16_t selector, X86Desc *d, unsigned vector, uint32_t ext);

/* Sets the accessed bit of a code or data descriptor, as loading it does. */
void x86_desc_touch(X86Cpu *c, X86Desc *d);

/* Segment register caches: from a descriptor, null, or V86 mode's. */
void x86_segment_from_desc(X86Segment *s, uint16_t selector, const X86Desc *d);
void x86_segment_null(X86Segment *s, uint16_t selector);
void x86_segment_v86(X86Segment *s, uint16_t selector);

/* #NP with the selector unless the descriptor (attributes `a`) is present. */
void x86_require_present(X86Cpu *c, unsigned a, uint16_t selector, uint32_t ext);

/* A stack segment for level `cpl`: `vector` (#GP, #TS) with the selector
 * unless it is a writable data segment of that level, #SS if absent. */
void x86_check_stack(X86Cpu *c, uint16_t selector, unsigned cpl, X86Desc *d, unsigned vector,
                     uint32_t ext);

/* Loads a data segment register (ES, DS, FS, GS) in protected mode with
 * the checks of MOV, faulting `vector` (#GP; #TS in a task switch). */
void x86_load_data_segment(X86Cpu *c, unsigned seg, uint16_t selector, unsigned vector);

/* ---- Segments and protection (x86_protect.c) ------------------------- */

/* Recomputes the mode from CR0.PE and EFLAGS.VM (the privilege level with
 * it: 0 in real mode, 3 in V86 mode, kept in protected mode, 0 when just
 * entered) and the ranges of every segment register. */
void x86_mode_update(X86Cpu *c);

/* Recomputes the ranges of segment register `seg` from its cache. */
void x86_segment_update(X86Cpu *c, unsigned seg);

/* Loads a segment register in real mode: the selector and the base only
 * (the limit and attributes stay, as on the 386). */
CORE_INLINE void x86_load_segment_real(X86Cpu *c, unsigned seg, uint16_t selector)
{
    c->s.seg[seg].selector = selector;
    c->s.seg[seg].base = (uint32_t)selector << 4;
}

/* MOV, POP and LDS-style loads of a data or stack segment register in
 * protected or V86 mode, with every check of the 386. */
void x86_load_segment_protected(X86Cpu *c, unsigned seg, uint16_t selector);

CORE_FORCE_INLINE void x86_load_segment(X86Cpu *c, unsigned seg, uint16_t selector)
{
    if (CORE_LIKELY(c->mode == X86_MODE_REAL)) {
        x86_load_segment_real(c, seg, selector);
    } else {
        x86_load_segment_protected(c, seg, selector);
    }
}

/* Far transfers in any mode: JMP and CALL to `selector`:`offset` (with
 * `size`-byte operands), RETF releasing `release` more bytes, IRET. */
void x86_far_jump(X86Cpu *c, uint16_t selector, uint32_t offset, unsigned size);
void x86_far_call(X86Cpu *c, uint16_t selector, uint32_t offset, unsigned size);
void x86_far_return(X86Cpu *c, unsigned size, uint32_t release);
void x86_iret(X86Cpu *c, unsigned size);

/* The flags POPF may change (faults in V86 mode below IOPL 3). */
uint32_t x86_popf_mask(X86Cpu *c, unsigned size);

CORE_FORCE_INLINE unsigned x86_iopl(const X86Cpu *c)
{
    return (c->s.eflags >> 12) & 3;
}

/* #GP(0) unless the program runs at privilege level 0 (or in real mode):
 * HLT, LGDT, MOV CRn and the other system instructions. */
CORE_FORCE_INLINE void x86_require_cpl0(X86Cpu *c)
{
    if (CORE_UNLIKELY(c->mode != X86_MODE_REAL && c->cpl != 0)) {
        x86_fault(c, X86_EXC_GP);
    }
}

/* #GP(0) when CPL > IOPL (V86: IOPL < 3): CLI, STI. */
CORE_FORCE_INLINE void x86_require_iopl(X86Cpu *c)
{
    if (CORE_UNLIKELY(c->mode != X86_MODE_REAL && c->cpl > x86_iopl(c))) {
        x86_fault(c, X86_EXC_GP);
    }
}

/* #UD outside protected mode: LAR, LSL, VERR, ARPL and the others of group 7. */
CORE_FORCE_INLINE void x86_require_protected(X86Cpu *c)
{
    if (CORE_UNLIKELY(c->mode != X86_MODE_PROTECTED)) {
        x86_fault(c, X86_EXC_UD);
    }
}

/* Port access: with CPL > IOPL, and always in V86 mode, the TSS's I/O
 * permission bitmap must allow every port of [port, port + size), else
 * #GP(0). */
void x86_check_io_bitmap(X86Cpu *c, uint32_t port, unsigned size);

CORE_FORCE_INLINE void x86_check_io(X86Cpu *c, uint32_t port, unsigned size)
{
    if (CORE_UNLIKELY(c->mode != X86_MODE_REAL) &&
        (c->mode == X86_MODE_V86 || c->cpl > x86_iopl(c))) {
        x86_check_io_bitmap(c, port, size);
    }
}

/* ---- The 387 (x86_fpu.c) ------------------------------------------------ */

/* Runs the ESC instruction `u` (D8-DF) with its memory operand at offset
 * `ea` of its segment when `mem`. */
void x86_fpu_execute(X86Cpu *c, const X86Uop *u, uint32_t ea, bool mem);
/* An unmasked FPU exception waits to be reported as #MF (486, CR0.NE). */
bool x86_fpu_error_pending(const X86Cpu *c);

/* FNINIT's state (also at reset). */
void x86_fpu_init_state(X86Cpu *c);

/* ---- Task switches (x86_task.c) --------------------------------------- */

/* What switches tasks: JMP, CALL, INT n, an exception or an interrupt
 * through a task gate, IRET with NT. */
enum { X86_TASK_JMP, X86_TASK_CALL, X86_TASK_INT, X86_TASK_IRET };

/* JMP or CALL (`kind`) to the TSS or task gate `selector` (descriptor `d`). */
void x86_task_transfer(X86Cpu *c, uint16_t selector, X86Desc *d, unsigned kind);

/* An interrupt or exception through the task gate `gate` of the IDT. */
void x86_task_gate_interrupt(X86Cpu *c, const X86Desc *gate, uint32_t return_eip,
                             bool push_error, uint32_t error, uint32_t ext);

/* IRET with NT: back to the task the TSS links to. */
void x86_task_return(X86Cpu *c);

/* LAR, LSL, VERR and VERW: false (ZF clear) when the selector does not
 * qualify; LAR's access rights, LSL's limit. */
bool x86_load_access_rights(X86Cpu *c, uint16_t selector, uint32_t *rights);
bool x86_load_limit(X86Cpu *c, uint16_t selector, uint32_t *limit);
bool x86_verify(X86Cpu *c, uint16_t selector, bool write);

/* LLDT and LTR. */
void x86_load_ldt(X86Cpu *c, uint16_t selector);
void x86_load_task_register(X86Cpu *c, uint16_t selector);

/* CR0 written by MOV CR0 or LMSW. */
void x86_write_cr0(X86Cpu *c, uint32_t value);

/* Paging switched on or off as CR0.PG says (also when changed from
 * outside, at the start of a run): the TLBs forget everything. */
void x86_paging_update(X86Cpu *c);

#endif /* EMU_X86_X86_INTERNAL_H */
