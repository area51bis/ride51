/*
 * emu/front/emu_screen.c - The machine's picture in the IDE's screen and
 * its running there (see emu_front.h).
 */
#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"

#include "core/alloc.h"
#include "plat/shared.h"

#include <stdio.h>

/* While the debugger has it stopped: how long a turn waits for requests. */
#define STOPPED_WAIT_MS 5

struct EmuScreen {
    PlatShared     *shared;
    RdpScreenWriter writer;
};

EmuScreen *emu_screen_open(const char *handle, const char *program)
{
    EmuScreen *s;
    PlatShared *shared = NULL;
    CoreError err;
    if (plat_shared_open(handle, &shared, &err) != CORE_STATUS_OK) {
        fprintf(stderr, "%s: %s\n", program, err.message);
        return NULL;
    }
    s = CORE_NEW(EmuScreen);
    s->shared = shared;
    if (!rdp_screen_writer_init(&s->writer, plat_shared_data(shared), plat_shared_size(shared))) {
        fprintf(stderr, "%s: the memory --screen names is not a screen\n", program);
        emu_screen_close(s);
        return NULL;
    }
    return s;
}

void emu_screen_close(EmuScreen *s)
{
    if (s != NULL) {
        plat_shared_destroy(s->shared);
        core_free(s);
    }
}

/* What a stop draws with. */
typedef struct Stop {
    EmuScreen              *screen;
    RdpServer              *server;
    const EmuScreenMachine *machine;
} Stop;

/* The machine stopped: its picture as its memory has it, told before the stop. */
static void draw_stopped(void *user)
{
    Stop *stop = (Stop *)user;
    if (stop->machine->draw(stop->machine->user, &stop->screen->writer, true)) {
        rdp_server_frame(stop->server);
    }
}

void emu_screen_run(EmuScreen *s, RdpServer *server, EmuPace *pace,
                    const EmuScreenMachine *machine, bool unlimited)
{
    Stop stop;
    stop.screen = s;
    stop.server = server;
    stop.machine = machine;
    rdp_server_set_on_stop(server, draw_stopped, &stop);
    for (;;) {
        bool waiting = !rdp_server_running(server);
        if (machine->input != NULL) {
            emu_input_poll(machine->input);
        }
        if (!emu_debug_turn(server, pace, machine->now, machine->user, unlimited,
                            waiting ? STOPPED_WAIT_MS : 0)) {
            rdp_server_set_on_stop(server, NULL, NULL);
            return;
        }
        if (machine->draw(machine->user, &s->writer, false)) {
            rdp_server_frame(server);
        }
        if (!waiting && !unlimited) {   /* to the next frame, taking requests (keys) at once */
            EmuTime phase = machine->picture_at != NULL ? machine->picture_at(machine->user) : 0;
            uint64_t ns = emu_pace_next_frame_ns(pace, machine->now(machine->user), phase);
            if (ns > 0 && !rdp_server_wait(server, (int)((ns + 999999u) / 1000000u))) {
                rdp_server_set_on_stop(server, NULL, NULL);
                return;
            }
        }
    }
}
