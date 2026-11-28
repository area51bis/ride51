/*
 * emu/front/emu_debug.c - Serving a machine to the debugger (see
 * emu_front.h).
 */
#include "emu/front/emu_front.h"

#include <stdio.h>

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
