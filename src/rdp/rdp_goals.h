/*
 * rdp/rdp_goals.h - The debugger's goals, run inside an emulator: the part
 * every debug target shares (D-050, 08 §3).
 *
 * A target (pc_debug, zx_debug) gives the few things that depend on its
 * CPU through RdpGoalOps: where the next instruction is, what kind it is,
 * the stack, running one instruction or a slice, its breakpoints. This
 * module keeps the debugger's breakpoints and goes toward the goals:
 *   - step into: one instruction; an interrupt that comes in first runs
 *     whole and the step is made after it (as the 8086's trap flag does);
 *     a halted CPU waits at full speed for the interrupt that wakes it,
 *     and the step ends when that returns;
 *   - step over: instructions the target calls calls (CALL, INT, RST,
 *     repeated block or string instructions) run at full speed to the
 *     instruction after them, at the same stack depth or above, so
 *     recursion does not stop early;
 *   - step out: instructions are stepped (calls run at full speed) until a
 *     return leaves the routine;
 *   - step range: steps until outside the ranges (a source line), over
 *     calls or into them.
 * A breakpoint met on the way stops any goal: an execution breakpoint
 * before its instruction (the CPU's), the target's others (memory, ports,
 * interrupts: set_watches) where the target says (execute returns BREAK
 * with the watch's index). A breakpoint with a condition (rdp_cond.h)
 * stops only when it holds, and one with a hit rule when its hits (counted
 * while the condition holds) say so; otherwise the goal goes on as if it
 * had not been met. A tracepoint (a breakpoint with a trace) that would
 * stop does not: what its trace captures is kept (rdp_goals_traces) and
 * the goal goes on, the slice ending there so that it is told at once.
 *
 * Code addresses are the target's own numbers (a PC's physical address, a
 * Z80's 16-bit address): one per instruction, the same however the
 * debugger wrote it. A breakpoint in a space of banked code (one with
 * windows: RdpSpace.window_bits) is the CPU's at every address of its
 * window's low bits, and stops only where the target translates the CPU's
 * position to it (its bank shown there); a step's range there is where its
 * bank is shown when the goal starts (at each window showing it: mirrors).
 *
 * Ownership: an RdpGoals lives inside its target. Thread-safety: none.
 */
#ifndef RDP_RDP_GOALS_H
#define RDP_RDP_GOALS_H

#include "rdp/rdp.h"
#include "rdp/rdp_cond.h"

CORE_EXTERN_C_BEGIN

/* A stack position: deeper is the same segment and a lower pointer. */
typedef struct RdpStackMark {
    uint32_t segment;
    uint64_t pointer;
} RdpStackMark;

typedef struct RdpGoalOps {
    /* The code address of the next instruction. */
    uint64_t (*here)(void *user);
    /* A debugger's address as a code address; false if it is none. */
    bool     (*code_address)(void *user, const RdpAddress *at, uint64_t *out);
    void     (*stack)(void *user, RdpStackMark *out);
    /* The next instruction's kind and length. */
    RdpFlow  (*flow)(void *user, unsigned *length);
    /* The code address `length` bytes after the next instruction's. */
    uint64_t (*after)(void *user, unsigned length);
    /* Halted, waiting for an interrupt: true, and where it goes on. */
    bool     (*halted)(void *user, uint64_t *resume);
    /* Interrupts taken so far (any count that changes when one is). */
    uint64_t (*interrupts)(void *user);
    /* The CPU's execution breakpoints, all of them. */
    void     (*set_breakpoints)(void *user, const uint64_t *at, unsigned count);
    /* The target's other breakpoints (memory, ports, interrupts), all of them; false if it has
     * not one's kind. NULL: it has none. */
    bool     (*set_watches)(void *user, const RdpBreak *list, unsigned count);
    /* The next run does not stop at a breakpoint where the CPU stands. */
    void     (*skip_breakpoint)(void *user);
    /* Runs one instruction (`one`) or a slice at full speed (about a
     * millisecond of emulated time). RDP_STOP_NONE: it ran; BREAK: it
     * stopped before an instruction at a breakpoint (info->breakpoint -1)
     * or where watch info->breakpoint stopped it; ENDED (the exit code in
     * `info`) or FAULT: the machine stopped by itself. */
    RdpStop  (*execute)(void *user, bool one, RdpStopInfo *info);
} RdpGoalOps;

#define RDP_GOALS_MAX_RANGES 256u
#define RDP_GOALS_MAX_TRACES 0x10000u   /* bytes of traces kept per slice; more are dropped */

/* A breakpoint as the goals keep it. */
#define RDP_GOALS_MAX_WINDOWS 16u   /* a banked breakpoint's places in the CPU's space */

typedef struct RdpGoalBreak {
    RdpBreak b;            /* its condition copied */
    uint64_t code;         /* EXEC: its code address (banked: none) */
    uint8_t  window_bits;  /* EXEC in banked code: its space's windows (0: not banked) */
    int      watch;        /* others: its index among the target's watches */
    uint32_t hits;
} RdpGoalBreak;

typedef struct RdpGoals {
    const RdpGoalOps *ops;
    void             *user;
    const RdpTarget  *target;        /* its registers and memory, for conditions */
    RdpGoalBreak     *breaks;        /* the debugger's, in its order */
    unsigned          break_count;
    unsigned          watch_count;   /* of them, the target's */
    bool              watch_stop;    /* the last stop was a watch's, at watch_at */
    uint64_t          watch_at;
    bool              temp_on;       /* the temporary breakpoint (after a call) */
    uint64_t          temp;
    RdpStackMark      temp_stack;    /* it counts only at this depth or above */
    int               mode;
    int               after;
    bool              over;          /* the range goal steps over calls */
    RdpStackMark      out_stack;     /* step out: the stack when it began */
    uint64_t          range_start[RDP_GOALS_MAX_RANGES];
    uint64_t          range_end[RDP_GOALS_MAX_RANGES];
    unsigned          range_count;
    CoreArray         traces;        /* uint8_t: the records not taken yet */
    bool              traces_taken;  /* rdp_goals_traces gave them: cleared at the next */
} RdpGoals;

void rdp_goals_init(RdpGoals *goals, const RdpGoalOps *ops, void *user,
                    const RdpTarget *target);
/* Clears the CPU's breakpoints. */
void rdp_goals_fini(RdpGoals *goals);

/* The RdpTarget functions of the same names. */
bool    rdp_goals_set_breakpoints(RdpGoals *goals, const RdpBreak *list, unsigned count);
void    rdp_goals_hits(const RdpGoals *goals, uint32_t *out, unsigned count);
void    rdp_goals_start(RdpGoals *goals, const RdpGoal *goal);
RdpStop rdp_goals_run(RdpGoals *goals, RdpStopInfo *info);
void    rdp_goals_pause(RdpGoals *goals);
/* The tracepoints met since the last call, taken (valid until the next run or call; NULL and
 * 0: none): records of u32 size (of the rest), u32 the breakpoint's index, u32 its hits, what
 * its trace captured (rdp_cond.h). */
const uint8_t *rdp_goals_traces(RdpGoals *goals, size_t *size);

CORE_EXTERN_C_END

#endif /* RDP_RDP_GOALS_H */
