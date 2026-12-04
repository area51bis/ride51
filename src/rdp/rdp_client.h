/*
 * rdp/rdp_client.h - The debugger's side of the debug protocol.
 *
 * Requests wait for their answer; events (the program stopped, ended,
 * wrote to its console) that arrive meanwhile are kept in order for
 * rdp_client_event.
 *
 * Failures: CORE_STATUS_ACCESS_DENIED when the emulator refused (the
 * message says why), CORE_STATUS_CANCELLED when it went away,
 * CORE_STATUS_TIMEOUT when it did not answer in time.
 */
#ifndef RDP_RDP_CLIENT_H
#define RDP_RDP_CLIENT_H

#include "core/status.h"
#include "rdp/rdp.h"

CORE_EXTERN_C_BEGIN

typedef struct RdpClient RdpClient;

/* Connects to the emulator listening on 127.0.0.1:`port` and says hello
 * with `token`. */
CoreStatus rdp_client_connect(uint16_t port, const char *token, RdpClient **out, CoreError *err);
void       rdp_client_destroy(RdpClient *client);

/* The emulator's name, from its hello. */
const char *rdp_client_emulator(const RdpClient *client);

/* How long requests wait for their answer (default 5000 ms). */
void rdp_client_set_timeout(RdpClient *client, int timeout_ms);

/* The target's description, kept by the client. */
CoreStatus rdp_client_describe(RdpClient *client, const RdpDescription **out, CoreError *err);

/* All registers, in the description's order; *count gets how many. */
CoreStatus rdp_client_registers(RdpClient *client, RdpValue *values, unsigned max,
                                unsigned *count, CoreError *err);
/* Writes a register; *position (may be NULL) gets where the next
 * instruction is now. */
CoreStatus rdp_client_set_register(RdpClient *client, unsigned index, const RdpValue *value,
                                   RdpAddress *position, CoreError *err);

/* `from` as an address of `space`; *ok false when it has none there. */
CoreStatus rdp_client_translate(RdpClient *client, const RdpAddress *from, unsigned space,
                                RdpAddress *out, bool *ok, CoreError *err);

/* Several ranges of any size (a panel, the watches): in one request when they fit in one
 * (RDP_READ_MAX bytes a range, 1 MB a request), else in as few as they need. A range
 * is `ok` when all of it could be read. */
typedef struct RdpRead {
    RdpAddress at;
    uint32_t   size;
    uint8_t   *out;
    bool       ok;
} RdpRead;

CoreStatus rdp_client_read(RdpClient *client, RdpRead *reads, unsigned count, CoreError *err);
CoreStatus rdp_client_write(RdpClient *client, const RdpAddress *at, const void *data,
                            uint32_t size, CoreError *err);

CoreStatus rdp_client_disassemble(RdpClient *client, const RdpAddress *at, RdpInsn *out,
                                  unsigned count, unsigned *got, CoreError *err);

typedef struct RdpBreakpoint {
    uint32_t id;     /* the debugger's own; STOPPED events give it back */
    RdpBreak b;      /* its condition is sent with it */
} RdpBreakpoint;

/* Replaces the set of breakpoints. */
CoreStatus rdp_client_set_breakpoints(RdpClient *client, const RdpBreakpoint *list,
                                      unsigned count, CoreError *err);

/* The hits of the breakpoints of the last set, in its order; *count gets how many. */
CoreStatus rdp_client_hits(RdpClient *client, uint32_t *out, unsigned max, unsigned *count,
                           CoreError *err);

CoreStatus rdp_client_go(RdpClient *client, const RdpGoal *goal, CoreError *err);
CoreStatus rdp_client_pause(RdpClient *client, CoreError *err);
/* The user's keys and mouse over the screen (also while it runs). */
CoreStatus rdp_client_input(RdpClient *client, const RdpInput *list, unsigned count,
                            CoreError *err);
CoreStatus rdp_client_quit(RdpClient *client, CoreError *err);

typedef struct RdpEvent {
    unsigned       type;         /* RDP_STOPPED, ENDED, OUTPUT, MODULE, FRAME, TRACE */
    RdpStop        why;          /* STOPPED */
    uint32_t       breakpoint;   /* STOPPED at a breakpoint: its id */
    uint32_t       hits;         /* ... its hits so far */
    bool           condition_error;   /* ... its condition could not be evaluated */
    RdpAddress     at;           /* STOPPED: where */
    int            exit_code;    /* ENDED */
    char           name[64];     /* MODULE (with `at`, its base) */
    const uint8_t *bytes;        /* OUTPUT, TRACE (its records), valid until the next call */
    size_t         size;
} RdpEvent;

/* The next event, waiting up to `timeout_ms` (-1: forever):
 * CORE_STATUS_TIMEOUT when none came. */
CoreStatus rdp_client_event(RdpClient *client, int timeout_ms, RdpEvent *out, CoreError *err);

/* Waits up to `timeout_ms` until the emulator sent something (or went away), without reading
 * it: true then. Another thread may wait while the client's own thread uses it (a thread
 * that wakes the client's when an event comes). */
bool rdp_client_wait(RdpClient *client, int timeout_ms);

CORE_EXTERN_C_END

#endif /* RDP_RDP_CLIENT_H */
