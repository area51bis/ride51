/*
 * emu/common/emu_sched.h - The event scheduler of a machine (07 §3, 06).
 *
 * Devices register their events once, when the machine is made, and then
 * schedule them at absolute master times (the PIT's next output edge, the
 * keyboard's next byte, ...). The machine runs its CPU until the earliest
 * event and fires the events that are due; nothing is polled per
 * instruction.
 *
 * The scheduler does not own the clock: the machine gives a function that
 * says what time it is (during a CPU run that is in the middle of the run)
 * and one that is told when an event is scheduled before the time the
 * current run was going to stop at, so the run can be cut short.
 *
 * No allocation after emu_sched_init; at most EMU_SCHED_MAX_EVENTS events.
 */
#ifndef EMU_COMMON_EMU_SCHED_H
#define EMU_COMMON_EMU_SCHED_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define EMU_SCHED_MAX_EVENTS 32

/* An event fires once per scheduling; `when` is the time it was due. */
typedef void (*EmuEventFn)(void *user, EmuTime when);

typedef struct EmuEvent {
    EmuTime    when;      /* EMU_TIME_NEVER when not scheduled */
    EmuEventFn fn;
    void      *user;
    const char *name;     /* for debuggers and tests */
} EmuEvent;

typedef struct EmuSched {
    EmuEvent  events[EMU_SCHED_MAX_EVENTS];
    unsigned  count;
    EmuTime   next;       /* the earliest `when` */
    unsigned  next_id;
    void     *clock_user;
    EmuTime (*now)(void *clock_user);
    void    (*sooner)(void *clock_user, EmuTime when);
} EmuSched;

/* `now` must not be NULL; `sooner` may be. */
void emu_sched_init(EmuSched *sched, EmuTime (*now)(void *user),
                    void (*sooner)(void *user, EmuTime when), void *user);

/* Registers an event (when the machine is made); returns its id. */
unsigned emu_sched_add(EmuSched *sched, const char *name, EmuEventFn fn, void *user);

/* Schedules event `id` at `when` (replacing an earlier scheduling). */
void emu_sched_at(EmuSched *sched, unsigned id, EmuTime when);
void emu_sched_cancel(EmuSched *sched, unsigned id);

CORE_INLINE EmuTime emu_sched_when(const EmuSched *sched, unsigned id)
{
    return sched->events[id].when;
}

CORE_INLINE EmuTime emu_sched_now(const EmuSched *sched)
{
    return sched->now(sched->clock_user);
}

/* The time of the earliest scheduled event, or EMU_TIME_NEVER. */
CORE_INLINE EmuTime emu_sched_next(const EmuSched *sched)
{
    return sched->next;
}

/* Fires, in time order, every event due at or before `now` (also those
 * that firing schedules within that time). */
void emu_sched_run_due(EmuSched *sched, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_SCHED_H */
