/*
 * emu/common/emu_sched.c - The event scheduler.
 *
 * Machines have a handful of events, so the earliest one is found by a
 * scan when it changes: no heap to maintain on the frequent reschedules.
 */
#include "emu/common/emu_sched.h"

#include "core/assert.h"

#include <string.h>

static void find_next(EmuSched *s)
{
    unsigned i;
    s->next = EMU_TIME_NEVER;
    s->next_id = 0;
    for (i = 0; i < s->count; i++) {
        if (s->events[i].when < s->next) {
            s->next = s->events[i].when;
            s->next_id = i;
        }
    }
}

void emu_sched_init(EmuSched *s, EmuTime (*now)(void *user),
                    void (*sooner)(void *user, EmuTime when), void *user)
{
    CORE_ASSERT(now != NULL);
    memset(s, 0, sizeof(*s));
    s->next = EMU_TIME_NEVER;
    s->now = now;
    s->sooner = sooner;
    s->clock_user = user;
}

unsigned emu_sched_add(EmuSched *s, const char *name, EmuEventFn fn, void *user)
{
    EmuEvent *e;
    CORE_ASSERT(s->count < EMU_SCHED_MAX_EVENTS && fn != NULL);
    e = &s->events[s->count];
    e->when = EMU_TIME_NEVER;
    e->fn = fn;
    e->user = user;
    e->name = name;
    return s->count++;
}

void emu_sched_at(EmuSched *s, unsigned id, EmuTime when)
{
    CORE_ASSERT(id < s->count);
    s->events[id].when = when;
    if (when < s->next) {
        s->next = when;
        s->next_id = id;
        if (s->sooner != NULL) {
            s->sooner(s->clock_user, when);
        }
    } else if (id == s->next_id) {
        find_next(s);
    }
}

void emu_sched_cancel(EmuSched *s, unsigned id)
{
    emu_sched_at(s, id, EMU_TIME_NEVER);
}

void emu_sched_run_due(EmuSched *s, EmuTime now)
{
    while (s->next <= now) {
        EmuEvent *e = &s->events[s->next_id];
        EmuTime when = e->when;
        e->when = EMU_TIME_NEVER;
        find_next(s);
        e->fn(e->user, when);
    }
}
