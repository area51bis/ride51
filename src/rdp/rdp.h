/*
 * rdp/rdp.h - The RIDE51 debug protocol: what an emulator offers a
 * debugger (D-050, 08 §3).
 *
 * The IDE and each emulator are separate programs. An emulator serves its
 * machine through an RdpTarget (rdp_server.h); the IDE talks to it with
 * rdp_client.h. Nothing here knows a platform: the target describes its
 * registers, flags and address spaces, disassembles, and runs toward the
 * debugger's goals (step into, over, out, out of a source line's address
 * ranges) by itself, so no message goes back and forth per instruction.
 *
 * Addresses: a space (the target's list), a segment (a segment value or
 * selector, a memory bank; 0 when the space has none) and an offset. A
 * target offers what its machine has: what the CPU sees, segmented or
 * flat; linear and physical memory; banks (a ZX Spectrum 128's, by bank
 * number); I/O ports. TRANSLATE gives an address in another space (a
 * selector:offset as linear, a CPU address as the bank behind it).
 *
 * Banked code: a space the CPU sees through windows (a bank's 16 KB, a
 * cartridge ROM's pages) says their size (RdpSpace.window_bits). Its
 * addresses are code too: an execution breakpoint there stops only where
 * the CPU runs that byte through whichever window shows it, and a source
 * line's ranges there are where it is shown when the goal starts (D-110).
 *
 * Register values are bytes, little-endian, as wide as the register (up to
 * 128 bits: the 387's 80-bit registers fit).
 *
 * Thread-safety: none; a server or client belongs to one thread.
 */
#ifndef RDP_RDP_H
#define RDP_RDP_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define RDP_VERSION 9

typedef struct RdpAddress {
    uint8_t  space;
    uint32_t segment;
    uint64_t offset;
} RdpAddress;

CORE_INLINE bool rdp_address_same(RdpAddress a, RdpAddress b)
{
    return a.space == b.space && a.segment == b.segment && a.offset == b.offset;
}

/* ---- Description ----------------------------------------------------------- */

typedef enum RdpRegisterKind {
    RDP_REG_GENERAL,
    RDP_REG_POINTER,     /* the instruction pointer */
    RDP_REG_STACK,
    RDP_REG_FLAGS,
    RDP_REG_SEGMENT,
    RDP_REG_CONTROL,
    RDP_REG_FLOAT        /* the 387's extended format (80 bits) */
} RdpRegisterKind;

typedef struct RdpRegister {
    const char *name;
    uint8_t     bits;
    uint8_t     kind;    /* RdpRegisterKind */
} RdpRegister;

/* A named field of a register (a flag). `views`: bit n for view n; 0: every view (a
 * target of one CPU). */
typedef struct RdpFlag {
    const char *name;
    uint8_t     reg;
    uint8_t     bit;
    uint8_t     width;
    uint8_t     views;
} RdpFlag;

/* A named part of a register, as a view shows it: AX is EAX's bits 0-15,
 * AH its bits 8-15. A field inside a wider field of the same view is
 * shown as its part. `views`: bit n for view n. */
typedef struct RdpField {
    const char *name;
    uint8_t     reg;
    uint8_t     bit;
    uint8_t     width;
    uint8_t     views;
} RdpField;

#define RDP_ALWAYS 0xFFu

/* A way to show the registers (real mode's 16-bit names, the 386's 32-bit
 * ones): a debugger starts with the first whose flag has `value` (or that
 * says RDP_ALWAYS); the user may choose another. At most 8.
 *
 * Several CPUs (version 8: the Mega Drive's 68000 and Z80): each view is
 * one CPU's (`cpu`; 0 the target's own, named by RdpDescription.cpu, the
 * others by their views' names); the registers of all of them are in one
 * list. A CPU's code is in a space of its own, where its view's CODE
 * pointer points: a stop's position says which CPU stopped; a goal says
 * which CPU it steps. */
typedef struct RdpView {
    const char *name;
    uint8_t     flag;    /* index in the flags, or RDP_ALWAYS */
    uint8_t     value;
    uint8_t     cpu;
} RdpView;

typedef enum RdpPointerKind {
    RDP_POINT_CODE,      /* where code runs: a symbol, the source line, the bytes */
    RDP_POINT_STACK,     /* words on a stack */
    RDP_POINT_DATA       /* bytes and characters */
} RdpPointerKind;

#define RDP_NO_REGISTER 0xFFu

/* An address made of registers, worth looking at when the machine stops:
 * CS:IP, SS:SP, DS:SI; a Z80's PC, SP, HL; a 6502's 0100h + S. The offset
 * is `base` plus the register, its low bits as many as the space's offsets
 * have. */
typedef struct RdpPointer {
    const char *name;
    uint8_t     space;
    uint8_t     segment;   /* a register, or RDP_NO_REGISTER */
    uint8_t     offset;    /* a register */
    uint8_t     kind;      /* RdpPointerKind */
    uint8_t     views;     /* the views it is in: bit n for view n (RDP_ALWAYS: all) */
    uint32_t    base;      /* added to the offset's register (a page's start) */
} RdpPointer;

#define RDP_VALUE_BYTES 16

typedef struct RdpValue {
    uint8_t bytes[RDP_VALUE_BYTES];   /* little-endian */
} RdpValue;

CORE_INLINE uint64_t rdp_value_u64(const RdpValue *v)
{
    uint64_t x = 0;
    unsigned i;
    for (i = 0; i < 8; i++) {
        x |= (uint64_t)v->bytes[i] << (8 * i);
    }
    return x;
}

CORE_INLINE RdpValue rdp_value_of(uint64_t x)
{
    RdpValue v;
    unsigned i;
    for (i = 0; i < RDP_VALUE_BYTES; i++) {
        v.bytes[i] = i < 8 ? (uint8_t)(x >> (8 * i)) : 0;
    }
    return v;
}

/* Bytes of a register's value on the wire. */
CORE_INLINE unsigned rdp_register_bytes(const RdpRegister *r)
{
    unsigned n = (r->bits + 7u) / 8u;
    return n > RDP_VALUE_BYTES ? RDP_VALUE_BYTES : n;
}

enum {
    /* Reading may change the machine (a target that cannot only look): a
     * debugger reads it only when asked to. */
    RDP_SPACE_READ_CHANGES = 0x01,
    RDP_SPACE_READ_ONLY    = 0x02
};

typedef struct RdpSpace {
    const char *name;
    uint8_t     segment_bits;   /* 0: the space has no segments */
    uint8_t     offset_bits;
    uint8_t     flags;          /* RDP_SPACE_* */
    uint32_t    segments;       /* how many segments (banks); 0: any value that fits */
    /* The CPU sees it through windows of 2^window_bits bytes (a ZX Spectrum 128's banks: 14):
     * a byte at an offset runs at the CPU's addresses with the same low bits, when its window
     * is there. 0: the CPU does not run it so (the CPU's own space, ports, video memory). */
    uint8_t     window_bits;
} RdpSpace;

enum {
    RDP_CAN_WRITE_REGISTERS = 0x01,
    RDP_CAN_WRITE_MEMORY    = 0x02,
    RDP_CAN_STEP_OVER       = 0x04,
    RDP_CAN_STEP_OUT        = 0x08,
    RDP_CAN_STEP_RANGE      = 0x10,
    RDP_CAN_BREAK_EXEC      = 0x20,
    RDP_CAN_BREAK_MEMORY    = 0x40,    /* reads and writes of memory */
    RDP_CAN_BREAK_IO        = 0x80,    /* IN and OUT */
    RDP_CAN_BREAK_INTERRUPT = 0x100,   /* interrupts taken */
    RDP_CAN_BREAK_MODE      = 0x200    /* the code becoming 32-bit */
};

typedef struct RdpDescription {
    const char        *platform;   /* "pc", "zx" */
    const char        *cpu;        /* "386", "z80" */
    uint32_t           can;        /* RDP_CAN_* */
    const RdpRegister *registers;
    unsigned           register_count;
    const RdpFlag     *flags;
    unsigned           flag_count;
    const RdpSpace    *spaces;
    unsigned           space_count;
    const RdpField    *fields;
    unsigned           field_count;
    const RdpView     *views;
    unsigned           view_count;
    const RdpPointer  *pointers;
    unsigned           pointer_count;
} RdpDescription;

/* The CPUs of a description: 1 + its views' highest `cpu`. */
CORE_INLINE unsigned rdp_cpu_count(const RdpDescription *d)
{
    unsigned i, count = 1;
    for (i = 0; i < d->view_count; i++) {
        if (d->views[i].cpu + 1u > count) {
            count = d->views[i].cpu + 1u;
        }
    }
    return count;
}

/* Whether a flag or a pointer whose `views` they are is in view `view`. */
CORE_INLINE bool rdp_in_view(uint8_t views, unsigned view)
{
    return views == 0 || views == RDP_ALWAYS || ((views >> view) & 1u) != 0;
}

/* The CPU whose code is in space `space` (a view of it has its CODE pointer there); 0 when
 * none says. */
CORE_INLINE unsigned rdp_cpu_of_space(const RdpDescription *d, unsigned space)
{
    unsigned p, v;
    for (p = 0; p < d->pointer_count; p++) {
        if (d->pointers[p].kind != RDP_POINT_CODE || d->pointers[p].space != space) {
            continue;
        }
        for (v = 0; v < d->view_count; v++) {
            if (rdp_in_view(d->pointers[p].views, v)) {
                return d->views[v].cpu;
            }
        }
    }
    return 0;
}

/* The bits `bit`..`bit + width - 1` of register `reg` of `values`. */
CORE_INLINE uint64_t rdp_register_bits(const RdpValue *values, unsigned reg, unsigned bit,
                                       unsigned width)
{
    uint64_t mask = width >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << width) - 1u;
    return (rdp_value_u64(&values[reg]) >> bit) & mask;
}

/* The view CPU `cpu`'s registers `values` (`count`) are in: the first of its views whose
 * flag has its value, or that is always; else its first; 0 when it has none. */
CORE_INLINE unsigned rdp_default_view(const RdpDescription *d, const RdpValue *values,
                                      unsigned count, unsigned cpu)
{
    unsigned i, first = d->view_count;
    for (i = 0; i < d->view_count; i++) {
        const RdpView *v = &d->views[i];
        const RdpFlag *f = v->flag < d->flag_count ? &d->flags[v->flag] : NULL;
        if (v->cpu != cpu) {
            continue;
        }
        first = first < i ? first : i;
        if (v->flag == RDP_ALWAYS ||
            (f != NULL && f->reg < count &&
             rdp_register_bits(values, f->reg, f->bit, f->width) == v->value)) {
            return i;
        }
    }
    return first < d->view_count ? first : 0u;
}

/* The first pointer of kind `kind` in view `view`, or -1. */
CORE_INLINE int rdp_pointer_of(const RdpDescription *d, unsigned kind, unsigned view)
{
    unsigned i;
    for (i = 0; i < d->pointer_count; i++) {
        if (d->pointers[i].kind == kind && rdp_in_view(d->pointers[i].views, view)) {
            return (int)i;
        }
    }
    return -1;
}

/* Where pointer `index` points with the registers `values` (`count`); false when its
 * registers are not among them. */
CORE_INLINE bool rdp_pointer_address(const RdpDescription *d, unsigned index,
                                     const RdpValue *values, unsigned count, RdpAddress *out)
{
    const RdpPointer *p = &d->pointers[index];
    unsigned bits = p->space < d->space_count ? d->spaces[p->space].offset_bits : 16u;
    uint64_t mask = bits >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << bits) - 1u;
    if (p->offset >= count || (p->segment != RDP_NO_REGISTER && p->segment >= count)) {
        return false;
    }
    out->space = p->space;
    out->segment = p->segment != RDP_NO_REGISTER ? (uint32_t)rdp_value_u64(&values[p->segment])
                                                 : 0u;
    out->offset = (p->base + rdp_value_u64(&values[p->offset])) & mask;
    return true;
}

/* ---- Breakpoints -------------------------------------------------------------- */

typedef enum RdpBreakKind {
    RDP_BREAK_EXEC,        /* before the instruction at `at` */
    RDP_BREAK_MEMORY,      /* after an instruction that read or wrote [at, at + length) */
    RDP_BREAK_IO,          /* after an IN or OUT of ports [at, at + length) */
    RDP_BREAK_INTERRUPT,   /* at an interrupt of vectors [at.offset, + length): before a
                            * software one's instruction, at a hardware one's handler */
    RDP_BREAK_MODE         /* at the first instruction of 32-bit code entered by a far
                            * transfer from another code segment (a DOS extender starting its
                            * program: with a condition) */
} RdpBreakKind;

enum {
    RDP_ACCESS_READ  = 0x01,   /* memory reads, IN */
    RDP_ACCESS_WRITE = 0x02    /* memory writes, OUT */
};

/* When a breakpoint whose condition holds stops: every time, or by its hits (counted while
 * its condition holds). */
typedef enum RdpHitMode {
    RDP_HITS_ALWAYS,
    RDP_HITS_EQUAL,        /* the hits are hit_count */
    RDP_HITS_AT_LEAST,     /* ... at least hit_count */
    RDP_HITS_MULTIPLE      /* ... a multiple of hit_count */
} RdpHitMode;

typedef struct RdpBreak {
    uint8_t        kind;            /* RdpBreakKind */
    uint8_t        access;          /* MEMORY, IO: RDP_ACCESS_* */
    uint8_t        hit_mode;        /* RdpHitMode */
    RdpAddress     at;
    uint64_t       length;          /* MEMORY, IO, INTERRUPT: how many from `at` (0 as 1) */
    uint32_t       hit_count;
    const uint8_t *condition;       /* a condition program (rdp_cond.h), or NULL: none */
    uint32_t       condition_size;
    const uint8_t *trace;           /* a tracepoint's trace (rdp_cond.h), or NULL: none; met,
                                     * it is captured and the goal goes on (TRACE) */
    uint32_t       trace_size;
} RdpBreak;

/* An execution breakpoint at `at`, without a condition. */
CORE_INLINE RdpBreak rdp_break_exec(RdpAddress at)
{
    RdpBreak b;
    b.kind = RDP_BREAK_EXEC;
    b.access = 0;
    b.hit_mode = RDP_HITS_ALWAYS;
    b.at = at;
    b.length = 1;
    b.hit_count = 0;
    b.condition = NULL;
    b.condition_size = 0;
    b.trace = NULL;
    b.trace_size = 0;
    return b;
}

/* ---- Running ------------------------------------------------------------------ */

typedef enum RdpGoalKind {
    RDP_GO_RUN,
    RDP_GO_STEP_INTO,      /* one instruction (an interrupt that comes in runs whole) */
    RDP_GO_STEP_OVER,      /* one instruction; calls run until they come back */
    RDP_GO_STEP_OUT,       /* until the current routine returns */
    RDP_GO_STEP_RANGE,     /* until outside the ranges (a source line), into calls */
    RDP_GO_STEP_RANGE_OVER /* the same, over calls */
} RdpGoalKind;

typedef struct RdpRange {
    RdpAddress start;
    uint64_t   length;
} RdpRange;

typedef struct RdpGoal {
    RdpGoalKind     kind;
    const RdpRange *ranges;
    unsigned        range_count;
    unsigned        cpu;          /* the CPU stepped (RdpView.cpu); 0: the target's own */
} RdpGoal;

typedef enum RdpStop {
    RDP_STOP_NONE,         /* still going */
    RDP_STOP_BREAK,        /* at a breakpoint */
    RDP_STOP_STEP,         /* the goal was reached */
    RDP_STOP_PAUSE,        /* the debugger paused it */
    RDP_STOP_ENDED,        /* the program ended */
    RDP_STOP_FAULT,        /* the machine cannot go on */
    RDP_STOP_ATTACHED      /* stopped when the debugger came */
} RdpStop;

typedef struct RdpStopInfo {
    int      breakpoint;       /* RDP_STOP_BREAK: index in the last set given */
    int      exit_code;        /* RDP_STOP_ENDED */
    uint32_t hits;             /* RDP_STOP_BREAK: the breakpoint's hits so far */
    bool     condition_error;  /* RDP_STOP_BREAK: its condition could not be evaluated */
} RdpStopInfo;

/* What an instruction does to the flow of the program. */
typedef enum RdpFlow {
    RDP_FLOW_NEXT,       /* anything else */
    RDP_FLOW_CALL,       /* comes back to the next instruction: stepped over */
    RDP_FLOW_RETURN      /* returns to its caller (a conditional one too) */
} RdpFlow;

typedef struct RdpInsn {
    RdpAddress at;
    uint8_t    length;
    uint8_t    flow;       /* RdpFlow */
    uint8_t    bytes[16];
    char       text[64];
} RdpInsn;

/* What an emulator implements. Every function is called between runs. */
/* The user's keyboard and mouse over the emulator's screen in the IDE (D-051's integrated
 * mode), as the emulator's own window would have them (UIPictureListener). */
typedef enum RdpInputKind {
    RDP_INPUT_KEY_DOWN,      /* scancode: plat's (PlatScancode), by position */
    RDP_INPUT_KEY_UP,
    RDP_INPUT_KEY_REPEAT,    /* the host's auto-repeat of a held key */
    RDP_INPUT_MOTION,        /* dx, dy pixels over a picture shown width x height */
    RDP_INPUT_BUTTONS        /* buttons held: bit 0 left, 1 right, 2 middle */
} RdpInputKind;

typedef struct RdpInput {
    uint8_t  kind;           /* RdpInputKind */
    uint8_t  buttons;
    uint16_t scancode;
    int16_t  dx, dy;
    uint16_t width, height;
} RdpInput;

typedef struct RdpTarget {
    void *user;
    const RdpDescription *(*describe)(void *user);
    /* All registers, in the description's order. */
    void (*read_registers)(void *user, RdpValue *values);
    bool (*write_register)(void *user, unsigned index, const RdpValue *value);
    bool (*read_memory)(void *user, const RdpAddress *at, uint8_t *out, uint32_t size);
    bool (*write_memory)(void *user, const RdpAddress *at, const uint8_t *data, uint32_t size);
    /* Up to `count` instructions from `at`; how many. */
    unsigned (*disassemble)(void *user, const RdpAddress *at, RdpInsn *out, unsigned count);
    /* `from` as an address of space `space`; false when it has none there
     * (a bank not paged in, a page not present). */
    bool (*translate)(void *user, const RdpAddress *from, unsigned space, RdpAddress *out);
    /* Where the next instruction is. */
    void (*position)(void *user, RdpAddress *out);
    /* Replaces the breakpoints; false if the target has not one of their kinds. */
    bool (*set_breakpoints)(void *user, const RdpBreak *list, unsigned count);
    /* The hits of each breakpoint of the last set (`count` of them). */
    void (*hits)(void *user, uint32_t *out, unsigned count);
    /* Starts going toward `goal` from where it stopped. */
    void (*start)(void *user, const RdpGoal *goal);
    /* Runs a short slice (about a millisecond of emulated time) toward the
     * goal. */
    RdpStop (*run)(void *user, RdpStopInfo *info);
    /* The debugger paused it: forget the goal. */
    void (*pause)(void *user);
    /* The tracepoints met since the last run (rdp_goals_traces' records), taken: valid until
     * the next run; NULL: none (a target without tracepoints may leave it NULL). */
    const uint8_t *(*traces)(void *user, size_t *size);
} RdpTarget;

CORE_EXTERN_C_END

#endif /* RDP_RDP_H */
