/*
 * emu/cpudebug/cpu_debug.c - A machine's debug target, the part every CPU shares (see
 * cpu_debug.h).
 */
#include "emu/cpudebug/cpu_debug.h"

#include "core/alloc.h"

#include <string.h>

/* ---- Several CPUs ----------------------------------------------------------------- */

#define CPU_SHIFT 32

/* The CPU whose code is in `space` (the first when none's is). */
static unsigned cpu_of_space(const CpuDebug *d, unsigned space)
{
    unsigned i;
    for (i = 1; i < d->cpu_count; i++) {
        if (d->code_space[i] == space) {
            return i;
        }
    }
    return 0;
}

static CpuDebug *current(const CpuDebug *d)
{
    return d->cpus[d->current];
}

static uint64_t tagged(unsigned cpu, uint64_t code)
{
    return (uint64_t)cpu << CPU_SHIFT | code;
}

static uint64_t untagged(uint64_t code)
{
    return code & (((uint64_t)1 << CPU_SHIFT) - 1u);
}

/* ---- Disassembly ---------------------------------------------------------------- */

static unsigned disassemble(void *user, const RdpAddress *at, RdpInsn *out, unsigned count)
{
    const CpuDebug *t = (const CpuDebug *)user;
    unsigned space = at->space, cpu = cpu_of_space(t, space), n, i;
    CpuDebug *d = t->cpus[cpu];
    uint32_t address = (uint32_t)at->offset & d->address_mask;
    if (space != t->code_space[cpu]) {   /* no CPU's code */
        return 0;
    }
    for (n = 0; n < count; n++) {
        d->decode(d, address, &out[n]);
        out[n].at.space = (uint8_t)space;
        out[n].at.segment = 0;
        out[n].at.offset = address;
        for (i = 0; i < out[n].length; i++) {
            out[n].bytes[i] = cpu_debug_peek(d, (address + i) & d->address_mask);
        }
        address = (address + out[n].length) & d->address_mask;
    }
    return n;
}

static void position(void *user, RdpAddress *out)
{
    CpuDebug *d = (CpuDebug *)user, *c = current(d);
    out->space = d->code_space[d->current];
    out->segment = 0;
    out->offset = c->cpu->here(c);
}

/* ---- Goals: the part every CPU shares -------------------------------------------- */

bool cpu_debug_code_address(void *user, const RdpAddress *at, uint64_t *out)
{
    uint32_t mask = ((const CpuDebug *)user)->address_mask;
    *out = at->offset & mask;
    return at->space == 0 && at->offset <= mask;
}

void cpu_debug_set_breakpoints(void *user, const uint64_t *at, unsigned count)
{
    CpuDebug *d = (CpuDebug *)user;
    unsigned i;
    for (i = 0; i < d->break_count; i++) {
        d->ops->set_breakpoint(d->machine, d->breaks[i], false);
    }
    core_free(d->breaks);
    d->breaks = (uint32_t *)core_alloc((count ? count : 1u) * sizeof(uint32_t));
    for (i = 0; i < count; i++) {
        d->breaks[i] = (uint32_t)at[i];
        d->ops->set_breakpoint(d->machine, d->breaks[i], true);
    }
    d->break_count = count;
}

/* One breakpoint as a watch; false if it cannot be. */
static bool watch_of(const CpuDebug *d, const RdpBreak *b, EmuWatch *w)
{
    uint64_t length = b->length ? b->length : 1, first = b->at.offset;
    uint64_t limit = (uint64_t)d->address_mask + 1u;
    bool ok = true;
    w->access = (uint8_t)((b->access & RDP_ACCESS_READ ? EMU_WATCH_READ : 0u) |
                          (b->access & RDP_ACCESS_WRITE ? EMU_WATCH_WRITE : 0u));
    switch (b->kind) {
    case RDP_BREAK_MEMORY:
        w->kind = EMU_WATCH_MEMORY;
        if (d->banks.space != 0 && b->at.space == d->banks.space) {
            w->kind = EMU_WATCH_BANK;
            ok = b->at.segment < d->banks.count && first < d->banks.size;
            first += b->at.segment * d->banks.size;
            limit = (uint64_t)d->banks.count * d->banks.size;
        } else {
            ok = b->at.space == 0;
        }
        break;
    case RDP_BREAK_IO:
        w->kind = EMU_WATCH_PORT;
        ok = d->ports;
        break;
    case RDP_BREAK_INTERRUPT:
        w->kind = EMU_WATCH_INTERRUPT;
        limit = d->vectors;
        break;
    default:
        return false;
    }
    w->first = (uint32_t)first;
    w->last = (uint32_t)(first + length - 1u);
    return ok && first + length <= limit;
}

bool cpu_debug_set_watches(void *user, const RdpBreak *list, unsigned count)
{
    CpuDebug *d = (CpuDebug *)user;
    EmuWatch *watches = (EmuWatch *)core_alloc((count ? count : 1u) * sizeof(EmuWatch));
    unsigned i;
    bool ok = true;
    for (i = 0; i < count && ok; i++) {
        ok = watch_of(d, &list[i], &watches[i]);
    }
    if (ok) {
        d->ops->set_watches(d->machine, watches, count);
    }
    core_free(watches);
    return ok;
}

RdpStop cpu_debug_execute(void *user, bool one, RdpStopInfo *info)
{
    CpuDebug *d = (CpuDebug *)user;
    const CpuDebugOps *ops = d->ops;
    unsigned watch;
    if (ops->execute != NULL) {
        return ops->execute(d->machine, one, info);
    }
    EmuTime span = one ? 1u : ops->per_second(d->machine) / 1000u;
    switch (ops->run(d->machine, ops->now(d->machine) + span)) {
    case EMU_STOP_BREAK:
        return RDP_STOP_BREAK;
    case EMU_STOP_WATCH:
        if (!ops->watch_hit(d->machine, &watch)) {
            return RDP_STOP_NONE;
        }
        info->breakpoint = (int)watch;
        return RDP_STOP_BREAK;
    default:
        return RDP_STOP_NONE;
    }
}

/* ---- Goals over several CPUs: the selected one's, its code addresses tagged ----------- */

static uint64_t multi_here(void *user)
{
    CpuDebug *d = (CpuDebug *)user, *c = current(d);
    return tagged(d->current, c->cpu->here(c));
}

static bool multi_code_address(void *user, const RdpAddress *at, uint64_t *out)
{
    CpuDebug *d = (CpuDebug *)user;
    unsigned cpu = cpu_of_space(d, at->space);
    RdpAddress own = *at;
    CpuDebug *c = d->cpus[cpu];
    if (cpu != 0) {
        own.space = 0;   /* as the CPU's part has its code */
    }
    if (!c->cpu->code_address(c, &own, out)) {
        return false;
    }
    *out = tagged(cpu, *out);
    return true;
}

static void multi_stack(void *user, RdpStackMark *out)
{
    CpuDebug *c = current((CpuDebug *)user);
    c->cpu->stack(c, out);
}

static RdpFlow multi_flow(void *user, unsigned *length)
{
    CpuDebug *c = current((CpuDebug *)user);
    return c->cpu->flow(c, length);
}

static uint64_t multi_after(void *user, unsigned length)
{
    CpuDebug *d = (CpuDebug *)user, *c = current(d);
    return tagged(d->current, c->cpu->after(c, length));
}

static bool multi_halted(void *user, uint64_t *resume)
{
    CpuDebug *d = (CpuDebug *)user, *c = current(d);
    bool halted = c->cpu->halted(c, resume);
    *resume = tagged(d->current, *resume);
    return halted;
}

static uint64_t multi_interrupts(void *user)
{
    CpuDebug *c = current((CpuDebug *)user);
    return c->cpu->interrupts(c);
}

/* Each CPU its own. */
static void multi_set_breakpoints(void *user, const uint64_t *at, unsigned count)
{
    CpuDebug *d = (CpuDebug *)user;
    uint64_t *own = (uint64_t *)core_alloc((count ? count : 1u) * sizeof(uint64_t));
    unsigned cpu, i, n;
    for (cpu = 0; cpu < d->cpu_count; cpu++) {
        CpuDebug *c = d->cpus[cpu];
        for (i = n = 0; i < count; i++) {
            if ((at[i] >> CPU_SHIFT) == cpu) {
                own[n++] = untagged(at[i]);
            }
        }
        c->cpu->set_breakpoints(c, own, n);
    }
    core_free(own);
}

/* The CPU a watch is for: memory in another CPU's code space is that CPU's (as its own space
 * 0); the rest the first's. */
static unsigned watch_cpu(const CpuDebug *d, const RdpBreak *b, RdpBreak *own)
{
    unsigned cpu = b->kind == RDP_BREAK_MEMORY ? cpu_of_space(d, b->at.space) : 0u;
    *own = *b;
    if (cpu != 0) {
        own->at.space = 0;
    }
    return cpu;
}

/* Each CPU its own; the others' in its list as watches never met, so that a watch's index is
 * the list's for every CPU. */
static bool multi_set_watches(void *user, const RdpBreak *list, unsigned count)
{
    static const EmuWatch NEVER = { EMU_WATCH_MEMORY, 0, UINT32_MAX, 0 };
    CpuDebug *d = (CpuDebug *)user;
    size_t size = (count ? count : 1u) * sizeof(EmuWatch);
    EmuWatch *own = (EmuWatch *)core_alloc(size * d->cpu_count);
    unsigned cpu, i;
    bool ok = true;
    for (i = 0; i < count * d->cpu_count; i++) {
        own[i] = NEVER;
    }
    for (i = 0; i < count && ok; i++) {
        RdpBreak b;
        cpu = watch_cpu(d, &list[i], &b);
        ok = d->cpus[cpu]->ops->set_watches != NULL &&
             watch_of(d->cpus[cpu], &b, &own[cpu * count + i]);
    }
    for (cpu = 0; cpu < d->cpu_count && ok; cpu++) {
        CpuDebug *c = d->cpus[cpu];
        if (c->ops->set_watches != NULL) {
            c->ops->set_watches(c->machine, own + cpu * count, count);
        }
    }
    core_free(own);
    return ok;
}

static void multi_skip_breakpoint(void *user)
{
    CpuDebug *c = current((CpuDebug *)user);
    c->cpu->skip_breakpoint(c);
}

static RdpStop multi_execute(void *user, bool one, RdpStopInfo *info)
{
    CpuDebug *c = current((CpuDebug *)user);
    return c->cpu->execute(c, one, info);
}

static const RdpGoalOps MULTI_OPS = {
    multi_here, multi_code_address, multi_stack, multi_flow, multi_after, multi_halted,
    multi_interrupts, multi_set_breakpoints, multi_set_watches, multi_skip_breakpoint,
    multi_execute
};

/* The CPUs not selected that stand at one of their breakpoints leave it. */
static void leave_others(CpuDebug *d)
{
    unsigned cpu, i;
    for (cpu = 0; cpu < d->cpu_count; cpu++) {
        CpuDebug *c = d->cpus[cpu];
        uint64_t at = c->cpu->here(c);
        for (i = 0; cpu != d->current && i < c->break_count; i++) {
            if (c->breaks[i] == at) {
                c->cpu->skip_breakpoint(c);
                break;
            }
        }
    }
}

void cpu_debug_add_cpu(CpuDebug *d, CpuDebug *other, unsigned space)
{
    if (d->cpu_count == CPU_DEBUG_MAX_CPUS) {
        return;
    }
    d->cpus[d->cpu_count] = other;
    d->code_space[d->cpu_count] = (uint8_t)space;
    d->cpu_count++;
    rdp_goals_fini(&d->goals);
    rdp_goals_init(&d->goals, &MULTI_OPS, d, &d->target);
}

void cpu_debug_select(CpuDebug *d, unsigned cpu)
{
    d->current = cpu < d->cpu_count ? cpu : 0u;
}

/* ---- The target's run ---------------------------------------------------------- */

static bool set_breakpoints(void *user, const RdpBreak *list, unsigned count)
{
    return rdp_goals_set_breakpoints(&((CpuDebug *)user)->goals, list, count);
}

static void hits(void *user, uint32_t *out, unsigned count)
{
    rdp_goals_hits(&((CpuDebug *)user)->goals, out, count);
}

static void start(void *user, const RdpGoal *goal)
{
    CpuDebug *d = (CpuDebug *)user;
    if (d->cpu_count > 1) {
        cpu_debug_select(d, goal->cpu);
        leave_others(d);
    }
    rdp_goals_start(&d->goals, goal);
}

static RdpStop run(void *user, RdpStopInfo *info)
{
    return rdp_goals_run(&((CpuDebug *)user)->goals, info);
}

static void pause(void *user)
{
    rdp_goals_pause(&((CpuDebug *)user)->goals);
}

static const uint8_t *traces(void *user, size_t *size)
{
    return rdp_goals_traces(&((CpuDebug *)user)->goals, size);
}

/* ---- Object ------------------------------------------------------------------- */

static const RdpDescription *describe(void *user)
{
    return ((const CpuDebug *)user)->description;
}

void cpu_debug_init(CpuDebug *d, const RdpGoalOps *cpu, CpuDebugDecode decode,
                    uint32_t vectors, bool ports, const CpuDebugOps *ops, void *machine)
{
    memset(d, 0, sizeof *d);
    d->ops = ops;
    d->machine = machine;
    d->cpu = cpu;
    d->decode = decode;
    d->address_mask = 0xFFFFu;
    d->vectors = vectors;
    d->ports = ports;
    d->cpus[0] = d;
    d->cpu_count = 1;
    d->target.user = d;
    d->target.describe = describe;
    d->target.disassemble = disassemble;
    d->target.position = position;
    d->target.set_breakpoints = set_breakpoints;
    d->target.hits = hits;
    d->target.start = start;
    d->target.run = run;
    d->target.pause = pause;
    d->target.traces = traces;
    rdp_goals_init(&d->goals, cpu, d, &d->target);
}

void cpu_debug_fini(CpuDebug *d)
{
    rdp_goals_fini(&d->goals);   /* clears its breakpoints */
    d->ops->set_watches(d->machine, NULL, 0);
    core_free(d->breaks);
    d->breaks = NULL;
}
