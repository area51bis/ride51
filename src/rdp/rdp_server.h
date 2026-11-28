/*
 * rdp/rdp_server.h - The emulator's side of the debug protocol.
 *
 * The emulator's main loop calls rdp_server_serve: it accepts the
 * debugger, answers its requests, and while the target runs, runs it slice
 * after slice, looking for requests (a pause) between slices; when the
 * target stops it tells the debugger. Requests are answered while the
 * target runs too (memory and registers between slices).
 *
 * A connection must start with HELLO and the token the emulator was given,
 * or it is closed.
 */
#ifndef RDP_RDP_SERVER_H
#define RDP_RDP_SERVER_H

#include "core/status.h"
#include "plat/net.h"
#include "rdp/rdp.h"

CORE_EXTERN_C_BEGIN

typedef struct RdpServer RdpServer;

/* Serves `target` to debuggers that connect to `listener` (taken) with
 * `token`; `name` is the emulator's. The target starts stopped. */
RdpServer *rdp_server_create(const RdpTarget *target, PlatSocket *listener, const char *name,
                             const char *token);
void       rdp_server_destroy(RdpServer *server);

/* Does what is due: waits up to `wait_ms` for a debugger or a request when
 * nothing runs, else runs one slice. False when debugging is over (QUIT,
 * or the debugger went away). */
bool rdp_server_serve(RdpServer *server, int wait_ms);

/* The target is running toward a goal (the emulator paces it). */
bool rdp_server_running(const RdpServer *server);

/* A program was loaded at `base` (a MODULE event, now or after HELLO). */
void rdp_server_module(RdpServer *server, const char *name, const RdpAddress *base);

/* Where INPUT requests go (the emulator's front: its keyboard and mouse); without one they
 * are refused. */
typedef void (*RdpInputFn)(void *user, const RdpInput *input);
void rdp_server_set_input(RdpServer *server, RdpInputFn fn, void *user);

/* A new picture is in the shared screen (a FRAME event). */
void rdp_server_frame(RdpServer *server);

/* Called when the target stops after running or ends (not the stop a debugger finds when
 * it comes), before the debugger is told: the emulator's front draws the machine's picture
 * as it is then (and tells it with rdp_server_frame), so the debugger has it with the stop,
 * and a program that ended leaves its last picture whole. NULL: none. */
typedef void (*RdpStopFn)(void *user);
void rdp_server_set_on_stop(RdpServer *server, RdpStopFn fn, void *user);

/* Waits up to `wait_ms` for requests and answers them, without running the target (while
 * it runs too: the emulator waits for its next frame). False when debugging is over. */
bool rdp_server_wait(RdpServer *server, int wait_ms);

/* What the program wrote to its console (an OUTPUT event). */
void rdp_server_output(RdpServer *server, const uint8_t *bytes, size_t count);

CORE_EXTERN_C_END

#endif /* RDP_RDP_SERVER_H */
