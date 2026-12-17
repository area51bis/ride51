/*
 * emu/front/emu_debug.c - Serving a machine to the debugger (see
 * emu_front.h).
 */
#include "emu/front/emu_front.h"

#include <stdio.h>
#include <string.h>

RdpServer *emu_debug_listen(const RdpTarget *target, int port, const char *program,
                            const char *token)
{
    PlatSocket *listener;
    uint16_t bound;
    CoreError err;
    if (plat_socket_listen((uint16_t)port, &listener, &bound, &err) != CORE_STATUS_OK) {
        fprintf(stderr, "%s: %s\n", program, err.message);
        return NULL;
    }
    fprintf(stderr, "%s: debug port %u\n", program, (unsigned)bound);
    fflush(stderr);
    return rdp_server_create(target, listener, program, token);
}

/* A minute, in the targets' slices (about a millisecond each). */
#define ENTRY_SLICES 60000u

/* Runs the target to `entry` (where check(user) says, if given): false if it stops otherwise
 * or not within ENTRY_SLICES. */
static bool run_to(const RdpTarget *t, long entry, EmuEntryCheck check, void *user,
                   uint8_t space)
{
    RdpAddress at;
    RdpBreak b;
    RdpGoal goal;
    RdpStopInfo info;
    RdpStop stop = RDP_STOP_NONE;
    unsigned slices = 0;
    at.space = space;
    at.segment = 0;
    at.offset = (uint32_t)entry;
    b = rdp_break_exec(at);
    if (!t->set_breakpoints(t->user, &b, 1)) {
        return false;
    }
    memset(&goal, 0, sizeof goal);
    goal.kind = RDP_GO_RUN;
    t->start(t->user, &goal);
    while (stop == RDP_STOP_NONE && slices++ < ENTRY_SLICES) {
        info.breakpoint = -1;
        stop = t->run(t->user, &info);
        if (stop == RDP_STOP_BREAK && check != NULL && !check(user)) {
            t->start(t->user, &goal);   /* another's code at that address: on, past it */
            stop = RDP_STOP_NONE;
        }
    }
    t->set_breakpoints(t->user, NULL, 0);
    return stop == RDP_STOP_BREAK;
}

RdpServer *emu_debug_start(const RdpTarget *target, const EmuOptions *c, const char *program,
                           long entry, EmuEntryCheck check, void *user, const char *module,
                           uint8_t space)
{
    RdpServer *server = emu_debug_listen(target, c->debug_port, program, c->debug_token);
    RdpAddress base;
    if (server == NULL) {
        return NULL;
    }
    if (entry >= 0 && !run_to(target, entry, check, user, space)) {
        fprintf(stderr, "%s: the program did not reach %04lXh\n", program, (unsigned long)entry);
        rdp_server_destroy(server);
        return NULL;
    }
    base.space = space;   /* programs are at their own addresses */
    base.segment = 0;
    base.offset = 0;
    rdp_server_module(server, module, &base);
    return server;
}

bool emu_windowed(const EmuOptions *c)
{
    return !c->headless && (c->debug_port < 0 || c->screen == NULL);
}

int emu_run(const EmuOptions *c, const EmuRunner *r, void *front)
{
    RdpServer *server;
    int result;
    if (c->debug_port < 0) {
        return c->headless ? r->headless(front) : r->window(front);
    }
    server = r->debug_start(front);
    if (server == NULL) {
        result = EMU_EXIT_FAILED;
    } else if (c->screen != NULL) {
        result = r->integrated(front) ? 0 : EMU_EXIT_FAILED;
    } else if (c->headless) {
        while (rdp_server_serve(server, 50)) {
        }
        result = 0;
    } else {
        result = r->window(front);
    }
    r->debug_end(front);
    return result;
}

bool emu_debug_turn(RdpServer *server, EmuPace *pace, EmuTime (*now)(void *user), void *user,
                    bool unlimited, int wait_ms)
{
    bool going = true;
    if (rdp_server_running(server)) {
        EmuTime target = emu_pace_target(pace, now(user), unlimited);
        while (going && rdp_server_running(server) && now(user) < target) {
            going = rdp_server_serve(server, 0);
        }
        return going;
    }
    going = rdp_server_serve(server, wait_ms);
    emu_pace_restart(pace, now(user));   /* stopped time is not owed */
    return going;
}
