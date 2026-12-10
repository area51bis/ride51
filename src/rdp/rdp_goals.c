/*
 * rdp/rdp_goals.c - The debugger's goals (see rdp_goals.h).
 */
#include "rdp/rdp_goals.h"

#include "core/alloc.h"

#include <string.h>

#define STEPS_PER_SLICE 20000u   /* instructions stepped before looking for requests */

/* What to do when the temporary breakpoint (after a call) is reached. */
typedef enum After {
    AFTER_NOTHING,   /* plain running */
    AFTER_STOP,      /* step over: done */
    AFTER_STEP,      /* an interrupt ran whole: now make the step */
    AFTER_OUT,       /* go on stepping out */
    AFTER_RANGE      /* go on stepping the range */
} After;

typedef enum Mode {
    MODE_STOPPED,
    MODE_RUN,        /* at full speed, to a breakpoint (or the temporary one) */
    MODE_STEP,       /* one instruction */
    MODE_OUT,
    MODE_RANGE
} Mode;

/* ---- Breakpoints -------------------------------------------------------------- */

/* How many windows of 2^`bits` bytes the CPU's space (the target's first) has, at most
 * RDP_GOALS_MAX_WINDOWS. */
static unsigned windows(const RdpGoals *g, unsigned bits)
{
    unsigned cpu = g->target->describe(g->target->user)->spaces[0].offset_bits;
    return cpu <= bits ? 1u
           : cpu - bits >= 4u ? RDP_GOALS_MAX_WINDOWS
                              : 1u << (cpu - bits);
}

/* The code addresses where banked breakpoint `b` may run (its offset in each window of the
 * CPU's space); how many. */
static unsigned banked_codes(const RdpGoals *g, const RdpGoalBreak *b, uint64_t *out)
{
    uint64_t low = b->b.at.offset & ((1ull << b->window_bits) - 1u);
    unsigned w, n = 0, count = windows(g, b->window_bits);
    for (w = 0; w < count; w++) {
        RdpAddress at;
        at.space = 0;
        at.segment = 0;
        at.offset = (uint64_t)w << b->window_bits | low;
        n += g->ops->code_address(g->user, &at, &out[n]);
    }
    return n;
}

/* Gives the CPU the debugger's execution breakpoints and the temporary one. */
static void apply(RdpGoals *g)
{
    uint64_t *all = (uint64_t *)core_alloc((g->break_count * RDP_GOALS_MAX_WINDOWS + 1u) *
                                           sizeof(uint64_t));
    unsigned i, n = 0;
    for (i = 0; i < g->break_count; i++) {
        const RdpGoalBreak *b = &g->breaks[i];
        if (b->b.kind == RDP_BREAK_EXEC && b->window_bits != 0) {
            n += banked_codes(g, b, &all[n]);
        } else if (b->b.kind == RDP_BREAK_EXEC) {
            all[n++] = b->code;
        }
    }
    if (g->temp_on) {
        all[n++] = g->temp;
    }
    g->ops->set_breakpoints(g->user, all, n);
    core_free(all);
}

/* The windows of the space of banked code `at` is in (RdpSpace.window_bits), or 0: not one
 * (nor can the target translate). */
static uint8_t banked_window(const RdpGoals *g, const RdpAddress *at)
{
    const RdpDescription *d = g->target->describe(g->target->user);
    if (at->space == 0 || at->space >= d->space_count || g->target->translate == NULL) {
        return 0;
    }
    return d->spaces[at->space].window_bits;
}

static void free_breaks(RdpGoalBreak *list, unsigned count)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        core_free((void *)list[i].b.condition);
        core_free((void *)list[i].b.trace);
    }
    core_free(list);
}

bool rdp_goals_set_breakpoints(RdpGoals *g, const RdpBreak *list, unsigned count)
{
    RdpGoalBreak *made = (RdpGoalBreak *)core_alloc_zero((count ? count : 1u) *
                                                         sizeof(RdpGoalBreak));
    RdpBreak *watches = (RdpBreak *)core_alloc((count ? count : 1u) * sizeof(RdpBreak));
    unsigned i, n = 0;
    bool ok = true;
    for (i = 0; i < count && ok; i++) {
        made[i].b = list[i];
        made[i].b.condition = NULL;
        if (list[i].condition_size > 0) {
            uint8_t *copy = (uint8_t *)core_alloc(list[i].condition_size);
            memcpy(copy, list[i].condition, list[i].condition_size);
            made[i].b.condition = copy;
        }
        made[i].b.trace = NULL;
        if (list[i].trace_size > 0) {
            uint8_t *copy = (uint8_t *)core_alloc(list[i].trace_size);
            memcpy(copy, list[i].trace, list[i].trace_size);
            made[i].b.trace = copy;
        }
        if (list[i].kind == RDP_BREAK_EXEC) {
            made[i].window_bits = banked_window(g, &list[i].at);
            ok = made[i].window_bits != 0 ||
                 g->ops->code_address(g->user, &list[i].at, &made[i].code);
            made[i].watch = -1;
        } else {
            made[i].watch = (int)n;
            watches[n++] = list[i];
        }
    }
    if (ok && (n > 0 || g->watch_count > 0)) {
        ok = g->ops->set_watches != NULL ? g->ops->set_watches(g->user, watches, n) : n == 0;
    }
    core_free(watches);
    if (!ok) {
        free_breaks(made, count);
        return false;
    }
    free_breaks(g->breaks, g->break_count);
    g->breaks = made;
    g->break_count = count;
    g->watch_count = n;
    apply(g);
    return true;
}

void rdp_goals_hits(const RdpGoals *g, uint32_t *out, unsigned count)
{
    unsigned i;
    for (i = 0; i < count; i++) {
        out[i] = i < g->break_count ? g->breaks[i].hits : 0;
    }
}

/* Whether banked breakpoint `b` is where the CPU stands: its position translated to the
 * breakpoint's space is the breakpoint's address (its bank shown there). */
static bool banked_here(const RdpGoals *g, const RdpGoalBreak *b)
{
    RdpAddress pos, in;
    g->target->position(g->target->user, &pos);
    return g->target->translate(g->target->user, &pos, b->b.at.space, &in) &&
           in.segment == b->b.at.segment && in.offset == b->b.at.offset;
}

/* The debugger's execution breakpoint at `address` (where the CPU stands), or -1. */
static int user_break_at(const RdpGoals *g, uint64_t address)
{
    unsigned i;
    for (i = 0; i < g->break_count; i++) {
        const RdpGoalBreak *b = &g->breaks[i];
        if (b->b.kind == RDP_BREAK_EXEC &&
            (b->window_bits != 0 ? banked_here(g, b) : b->code == address)) {
            return (int)i;
        }
    }
    return -1;
}

/* Whether the CPU has a breakpoint of the debugger's at `address`: one there, or a banked
 * one's place (its bank shown there or not). */
static bool cpu_break_at(const RdpGoals *g, uint64_t address)
{
    uint64_t codes[RDP_GOALS_MAX_WINDOWS];
    unsigned i, k, n;
    for (i = 0; i < g->break_count; i++) {
        const RdpGoalBreak *b = &g->breaks[i];
        if (b->b.kind != RDP_BREAK_EXEC) {
            continue;
        }
        if (b->window_bits == 0) {
            if (b->code == address) {
                return true;
            }
            continue;
        }
        n = banked_codes(g, b, codes);
        for (k = 0; k < n; k++) {
            if (codes[k] == address) {
                return true;
            }
        }
    }
    return false;
}

static int break_of_watch(const RdpGoals *g, int watch)
{
    unsigned i;
    for (i = 0; i < g->break_count; i++) {
        if (g->breaks[i].watch == watch && g->breaks[i].b.kind != RDP_BREAK_EXEC) {
            return (int)i;
        }
    }
    return -1;
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* Tracepoint `index` met: its record (when there is room for it). */
static void record(RdpGoals *g, int index)
{
    const RdpGoalBreak *b = &g->breaks[index];
    size_t start;
    uint8_t *p;
    if (g->traces_taken) {
        core_array_clear(&g->traces);
        g->traces_taken = false;
    }
    if (g->traces.count >= RDP_GOALS_MAX_TRACES) {
        return;
    }
    start = g->traces.count;
    core_array_push_n(&g->traces, 12);
    if (!rdp_trace_capture(b->b.trace, b->b.trace_size, g->target, &g->traces)) {
        core_array_resize(&g->traces, start);
        return;
    }
    p = (uint8_t *)g->traces.data + start;
    put_u32(p, (uint32_t)(g->traces.count - start - 4));
    put_u32(p + 4, (uint32_t)index);
    put_u32(p + 8, b->hits);
}

const uint8_t *rdp_goals_traces(RdpGoals *g, size_t *size)
{
    if (g->traces_taken) {
        core_array_clear(&g->traces);
        g->traces_taken = false;
    }
    *size = g->traces.count;
    if (*size == 0) {
        return NULL;
    }
    g->traces_taken = true;
    return (const uint8_t *)g->traces.data;
}

/* Whether breakpoint `index`, met, stops: its condition (one that cannot be evaluated stops,
 * and says so) and its hits; a tracepoint that would stop is recorded instead. */
static bool stops(RdpGoals *g, int index, RdpStopInfo *info)
{
    RdpGoalBreak *b = &g->breaks[index];
    bool holds = true, stop;
    info->condition_error = false;
    if (b->b.condition != NULL &&
        !rdp_condition_eval(b->b.condition, b->b.condition_size, g->target, &holds)) {
        info->condition_error = true;
        info->hits = b->hits;
        return true;
    }
    if (!holds) {
        return false;
    }
    b->hits++;
    info->hits = b->hits;
    switch (b->b.hit_mode) {
    case RDP_HITS_EQUAL:    stop = b->hits == b->b.hit_count; break;
    case RDP_HITS_AT_LEAST: stop = b->hits >= b->b.hit_count; break;
    case RDP_HITS_MULTIPLE: stop = b->b.hit_count != 0 && b->hits % b->b.hit_count == 0; break;
    default:                stop = true; break;
    }
    if (stop && b->b.trace != NULL) {
        record(g, index);
        return false;
    }
    return stop;
}

static uint64_t here(const RdpGoals *g)
{
    return g->ops->here(g->user);
}

static RdpStackMark stack(const RdpGoals *g)
{
    RdpStackMark s;
    g->ops->stack(g->user, &s);
    return s;
}

/* Goes on from a breakpoint where the CPU stands. */
static void leave_breakpoint(RdpGoals *g)
{
    uint64_t at = here(g);
    if (cpu_break_at(g, at) || (g->temp_on && g->temp == at) ||
        (g->watch_stop && g->watch_at == at)) {   /* an interrupt's, before its INT */
        g->ops->skip_breakpoint(g->user);
    }
    g->watch_stop = false;
}

/* Runs at full speed to `address` at the stack depth `s` or above. */
static void run_to(RdpGoals *g, uint64_t address, RdpStackMark s, After after)
{
    g->temp_on = true;
    g->temp = address;
    g->temp_stack = s;
    g->after = after;
    g->mode = MODE_RUN;
    apply(g);
}

static void drop_temp(RdpGoals *g)
{
    if (g->temp_on) {
        g->temp_on = false;
        apply(g);
    }
    g->after = AFTER_NOTHING;
}

/* ---- Running -------------------------------------------------------------------- */

/* Steps over the call where the CPU stands (its length given): to the
 * instruction after it. */
static void over_call(RdpGoals *g, unsigned length, After after)
{
    uint64_t next = g->ops->after(g->user, length);
    leave_breakpoint(g);
    run_to(g, next, stack(g), after);
}

/* A range's start as code addresses (up to RDP_GOALS_MAX_WINDOWS): banked code at each
 * window that shows its bank now (a mirrored bank: several); how many. */
static unsigned codes_of_range(const RdpGoals *g, const RdpAddress *at, uint64_t *out)
{
    uint64_t codes[RDP_GOALS_MAX_WINDOWS];
    RdpGoalBreak b;
    unsigned k, n, shown = 0;
    if (banked_window(g, at) == 0) {
        return g->ops->code_address(g->user, at, out) ? 1u : 0u;
    }
    memset(&b, 0, sizeof b);
    b.b.at = *at;
    b.window_bits = banked_window(g, at);
    n = banked_codes(g, &b, codes);
    for (k = 0; k < n; k++) {
        RdpAddress cpu, in;
        cpu.space = 0;
        cpu.segment = 0;
        cpu.offset = codes[k];
        if (g->target->translate(g->target->user, &cpu, at->space, &in) &&
            in.segment == at->segment && in.offset == at->offset) {
            out[shown++] = codes[k];
        }
    }
    return shown;
}

void rdp_goals_start(RdpGoals *g, const RdpGoal *goal)
{
    unsigned length, i, n = 0;
    drop_temp(g);
    g->range_count = 0;
    switch (goal->kind) {
    case RDP_GO_RUN:
        g->mode = MODE_RUN;
        leave_breakpoint(g);
        break;
    case RDP_GO_STEP_INTO:
        g->mode = MODE_STEP;
        break;
    case RDP_GO_STEP_OVER:
        if (g->ops->flow(g->user, &length) == RDP_FLOW_CALL) {
            over_call(g, length, AFTER_STOP);
        } else {
            g->mode = MODE_STEP;
        }
        break;
    case RDP_GO_STEP_OUT:
        g->mode = MODE_OUT;
        g->out_stack = stack(g);
        break;
    case RDP_GO_STEP_RANGE:
    case RDP_GO_STEP_RANGE_OVER:
        g->mode = MODE_RANGE;
        g->over = goal->kind == RDP_GO_STEP_RANGE_OVER;
        for (i = 0; i < goal->range_count; i++) {
            uint64_t starts[RDP_GOALS_MAX_WINDOWS];
            unsigned k, count = codes_of_range(g, &goal->ranges[i].start, starts);
            for (k = 0; k < count && n < RDP_GOALS_MAX_RANGES; k++, n++) {
                g->range_start[n] = starts[k];
                g->range_end[n] = starts[k] + goal->ranges[i].length;
            }
        }
        g->range_count = n;
        break;
    }
}

void rdp_goals_pause(RdpGoals *g)
{
    drop_temp(g);
    g->mode = MODE_STOPPED;
}

/* The machine stopped by itself: ended, or cannot go on. */
static RdpStop machine_stop(RdpGoals *g, RdpStop stop)
{
    g->mode = MODE_STOPPED;
    drop_temp(g);
    return stop;
}

/* The target stopped at its watch info->breakpoint: true (info->breakpoint the debugger's
 * index) if that breakpoint stops. */
static bool met_watch(RdpGoals *g, RdpStopInfo *info)
{
    int index = info->breakpoint >= 0 ? break_of_watch(g, info->breakpoint) : -1;
    if (index < 0 || !stops(g, index, info)) {
        return false;
    }
    info->breakpoint = index;
    g->watch_stop = true;
    g->watch_at = here(g);
    return true;
}

/* Executes one instruction of the program. An interrupt that comes in
 * first runs whole, to its return here, and then `later` says what to do
 * (make the step, or go on with the goal). Halted, the CPU waits at full
 * speed for the interrupt that wakes it and stops when that returns
 * (`woke`): the halt was the step. */
typedef enum StepResult { STEP_DONE, STEP_LATER, STEP_STOPPED } StepResult;

static StepResult step(RdpGoals *g, After later, After woke, RdpStop *stop, RdpStopInfo *info)
{
    uint64_t interrupts = g->ops->interrupts(g->user);
    uint64_t from = here(g), resume;
    RdpStackMark s = stack(g);
    RdpStop ran;
    if (g->ops->halted(g->user, &resume)) {
        run_to(g, resume, s, woke);
        return STEP_LATER;
    }
    leave_breakpoint(g);
    info->breakpoint = -1;
    ran = g->ops->execute(g->user, true, info);
    if (ran != RDP_STOP_NONE && ran != RDP_STOP_BREAK) {
        *stop = machine_stop(g, ran);
        return STEP_STOPPED;
    }
    if (ran == RDP_STOP_BREAK && met_watch(g, info)) {   /* the instruction met a watch */
        *stop = machine_stop(g, RDP_STOP_BREAK);
        return STEP_STOPPED;
    }
    if (g->ops->interrupts(g->user) != interrupts) {
        run_to(g, from, s, later);
        return STEP_LATER;
    }
    return STEP_DONE;
}

static bool in_ranges(const RdpGoals *g)
{
    uint64_t at = here(g);
    unsigned i;
    for (i = 0; i < g->range_count; i++) {
        if (at >= g->range_start[i] && at < g->range_end[i]) {
            return true;
        }
    }
    return false;
}

/* At the temporary breakpoint's depth or above (not deeper: recursion). */
static bool temp_depth(const RdpGoals *g)
{
    RdpStackMark s = stack(g);
    return s.segment == g->temp_stack.segment && s.pointer >= g->temp_stack.pointer;
}

/* Runs at full speed for a slice. */
static RdpStop run_free(RdpGoals *g, RdpStopInfo *info)
{
    RdpStop ran;
    uint64_t at;
    int index;
    info->breakpoint = -1;
    ran = g->ops->execute(g->user, false, info);
    if (ran == RDP_STOP_NONE) {
        return RDP_STOP_NONE;
    }
    if (ran != RDP_STOP_BREAK) {
        return machine_stop(g, ran);
    }
    if (info->breakpoint >= 0) {   /* a watch of the target */
        if (met_watch(g, info)) {
            return machine_stop(g, RDP_STOP_BREAK);
        }
        g->ops->skip_breakpoint(g->user);   /* one before an instruction: past it */
        return RDP_STOP_NONE;
    }
    at = here(g);
    index = user_break_at(g, at);
    if (index >= 0 && stops(g, index, info)) {
        info->breakpoint = index;
        g->mode = MODE_STOPPED;
        drop_temp(g);
        return RDP_STOP_BREAK;
    }
    if (!g->temp_on || at != g->temp || !temp_depth(g)) {
        g->ops->skip_breakpoint(g->user);   /* deeper (recursion): not yet */
        return RDP_STOP_NONE;
    }
    switch (g->after) {
    case AFTER_STEP:
        drop_temp(g);
        g->mode = MODE_STEP;
        return RDP_STOP_NONE;
    case AFTER_OUT:
        drop_temp(g);
        g->mode = MODE_OUT;
        return RDP_STOP_NONE;
    case AFTER_RANGE:
        drop_temp(g);
        g->mode = MODE_RANGE;
        return RDP_STOP_NONE;
    default:
        drop_temp(g);
        g->mode = MODE_STOPPED;
        return RDP_STOP_STEP;
    }
}

/* Out of the routine: a return that left the stack shallower than where
 * stepping out began. */
static bool returned(const RdpGoals *g)
{
    RdpStackMark s = stack(g);
    return s.segment != g->out_stack.segment || s.pointer > g->out_stack.pointer;
}

/* Steps toward the goal of the mode for a slice. */
static RdpStop run_steps(RdpGoals *g, RdpStopInfo *info)
{
    unsigned n;
    for (n = 0; n < STEPS_PER_SLICE && (g->mode == MODE_OUT || g->mode == MODE_RANGE); n++) {
        RdpStop stop = RDP_STOP_NONE;
        After go_on = g->mode == MODE_OUT ? AFTER_OUT : AFTER_RANGE;
        unsigned length;
        RdpFlow flow;
        int index;
        if (g->mode == MODE_RANGE && !in_ranges(g)) {
            g->mode = MODE_STOPPED;
            return RDP_STOP_STEP;
        }
        if (n > 0 && (index = user_break_at(g, here(g))) >= 0 && stops(g, index, info)) {
            info->breakpoint = index;
            g->mode = MODE_STOPPED;
            return RDP_STOP_BREAK;
        }
        if (n > 0 && g->traces.count > 0 && !g->traces_taken) {
            return RDP_STOP_NONE;   /* a tracepoint met: told at once */
        }
        flow = g->ops->flow(g->user, &length);
        if (flow == RDP_FLOW_CALL && (g->mode == MODE_OUT || g->over)) {
            over_call(g, length, go_on);
            return RDP_STOP_NONE;
        }
        switch (step(g, go_on, go_on, &stop, info)) {
        case STEP_STOPPED: return stop;
        case STEP_LATER: return RDP_STOP_NONE;
        case STEP_DONE: break;
        }
        if (g->mode == MODE_OUT && flow == RDP_FLOW_RETURN && returned(g)) {
            g->mode = MODE_STOPPED;
            return RDP_STOP_STEP;
        }
    }
    return RDP_STOP_NONE;
}

RdpStop rdp_goals_run(RdpGoals *g, RdpStopInfo *info)
{
    RdpStop stop = RDP_STOP_NONE;
    switch (g->mode) {
    case MODE_RUN:
        return run_free(g, info);
    case MODE_STEP:
        switch (step(g, AFTER_STEP, AFTER_STOP, &stop, info)) {
        case STEP_STOPPED: return stop;
        case STEP_LATER: return RDP_STOP_NONE;
        case STEP_DONE: break;
        }
        g->mode = MODE_STOPPED;
        return RDP_STOP_STEP;
    case MODE_OUT:
    case MODE_RANGE:
        return run_steps(g, info);
    default:
        return RDP_STOP_PAUSE;
    }
}

/* ---- Object ------------------------------------------------------------------- */

void rdp_goals_init(RdpGoals *g, const RdpGoalOps *ops, void *user, const RdpTarget *target)
{
    memset(g, 0, sizeof *g);
    g->ops = ops;
    g->user = user;
    g->target = target;
    g->mode = MODE_STOPPED;
    core_array_init(&g->traces, 1);
}

void rdp_goals_fini(RdpGoals *g)
{
    g->ops->set_breakpoints(g->user, NULL, 0);
    if (g->ops->set_watches != NULL && g->watch_count > 0) {
        g->ops->set_watches(g->user, NULL, 0);
    }
    free_breaks(g->breaks, g->break_count);
    g->breaks = NULL;
    g->break_count = 0;
    g->watch_count = 0;
    core_array_fini(&g->traces);
}
