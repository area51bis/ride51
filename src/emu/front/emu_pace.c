/*
 * emu/front/emu_pace.c - Emulated time paced by the host's clock (see
 * emu_front.h).
 */
#include "emu/front/emu_front.h"

#include "plat/time.h"

#define BEHIND_NS 100000000ull

void emu_pace_init(EmuPace *p, uint64_t hz, uint64_t frame, EmuTime now)
{
    p->hz = hz;
    p->frame = frame;
    emu_pace_restart(p, now);
}

void emu_pace_restart(EmuPace *p, EmuTime now)
{
    p->wall = plat_time_ns();
    p->emulated = now;
}

uint64_t emu_pace_next_frame_ns(const EmuPace *p, EmuTime now, EmuTime phase)
{
    EmuTime off = phase % p->frame;
    EmuTime next = now < off ? off : ((now - off) / p->frame + 1u) * p->frame + off;
    uint64_t due, wall = plat_time_ns();
    if (next <= p->emulated) {
        return 0;
    }
    due = p->wall + emu_muldiv(next - p->emulated, 1000000000u, p->hz, true);
    return due > wall ? due - wall : 0;
}

EmuTime emu_pace_target(EmuPace *p, EmuTime now, bool unlimited)
{
    EmuTime target;
    if (unlimited) {
        return now + p->frame;
    }
    target = p->emulated + emu_muldiv(plat_time_ns() - p->wall, p->hz, 1000000000u, false);
    if (target > now + emu_muldiv(BEHIND_NS, p->hz, 1000000000u, false)) {
        emu_pace_restart(p, now);   /* far behind (the host stopped us): from here */
        return now;
    }
    return target;
}
