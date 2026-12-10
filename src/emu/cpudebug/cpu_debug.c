/*
 * emu/cpudebug/cpu_debug.c - A machine's debug target, the part every CPU shares (see
 * cpu_debug.h).
 */
#include "emu/cpudebug/cpu_debug.h"

#include "core/alloc.h"

#include <string.h>

/* ---- Disassembly ---------------------------------------------------------------- */

static unsigned disassemble(void *user, const RdpAddress *at, RdpInsn *out, unsigned count)
{
    CpuDebug *d = (CpuDebug *)user;
    uint16_t address = (uint16_t)at->offset;
    unsigned n, i;
    if (at->space != 0) {
        return 0;
    }
    for (n = 0; n < count; n++) {
        d->decode(d, address, &out[n]);
        out[n].at.space = 0;
        out[n].at.segment = 0;
        out[n].at.offset = address;
        for (i = 0; i < out[n].length; i++) {
            out[n].bytes[i] = cpu_debug_peek(d, (uint16_t)(address + i));
        }
        address = (uint16_t)(address + out[n].length);
    }
    return n;
}

static void position(void *user, RdpAddress *out)
{
    CpuDebug *d = (CpuDebug *)user;
    out->space = 0;
    out->segment = 0;
    out->offset = d->cpu->here(d);
}

/* ---- Goals: the part every CPU shares -------------------------------------------- */

bool cpu_debug_code_address(void *user, const RdpAddress *at, uint64_t *out)
{
    CORE_UNUSED(user);
    *out = at->offset & 0xFFFFu;
    return at->space == 0 && at->offset <= 0xFFFFu;
}

void cpu_debug_set_breakpoints(void *user, const uint64_t *at, unsigned count)
{
    CpuDebug *d = (CpuDebug *)user;
    unsigned i;
    for (i = 0; i < d->break_count; i++) {
        d->ops->set_breakpoint(d->machine, d->breaks[i], false);
    }
    core_free(d->breaks);
    d->breaks = (uint16_t *)core_alloc((count ? count : 1u) * sizeof(uint16_t));
    for (i = 0; i < count; i++) {
        d->breaks[i] = (uint16_t)at[i];
        d->ops->set_breakpoint(d->machine, d->breaks[i], true);
    }
    d->break_count = count;
}

/* One breakpoint as a watch; false if it cannot be. */
static bool watch_of(const CpuDebug *d, const RdpBreak *b, EmuWatch *w)
{
    uint64_t length = b->length ? b->length : 1, first = b->at.offset, limit = 0x10000;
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
    return d->ops->execute(d->machine, one, info);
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
    rdp_goals_start(&((CpuDebug *)user)->goals, goal);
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

void cpu_debug_init(CpuDebug *d, const RdpGoalOps *cpu, CpuDebugDecode decode,
                    uint32_t vectors, bool ports, const CpuDebugOps *ops, void *machine)
{
    memset(d, 0, sizeof *d);
    d->ops = ops;
    d->machine = machine;
    d->cpu = cpu;
    d->decode = decode;
    d->vectors = vectors;
    d->ports = ports;
    d->target.user = d;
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
