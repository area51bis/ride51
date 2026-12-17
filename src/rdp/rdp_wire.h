/*
 * rdp/rdp_wire.h - The protocol on the wire.
 *
 * A message: u32 size of the rest, u16 type, u32 request id, payload. All
 * numbers little-endian; strings are u16 length and bytes; an address is
 * u8 space, u32 segment, u64 offset. Requests get a REPLY or a FAIL (u16
 * code, string) with their id; events have id 0.
 *
 * Payloads (request -> reply):
 *   HELLO        u16 version, str token -> u16 version, str emulator
 *   DESCRIBE     -> str platform, str cpu, u32 can,
 *                   u16 n {str name, u8 bits, u8 kind},
 *                   u16 n {str name, u8 reg, u8 bit, u8 width, u8 views},
 *                   u8 n {str name, u8 segment bits, u8 offset bits, u8 flags,
 *                         u32 segments, u8 window bits}, ... (fields, views with
 *                         their CPUs; pointers with their views)
 *   REGISTERS    -> u16 n {as many bytes as the register is wide}
 *   SET_REGISTER u16 index, the register's bytes -> (nothing)
 *   READ         u16 n {address, u32 size} -> n {u8 ok, size bytes}
 *   WRITE        address, u32 size, bytes -> (nothing)
 *   DISASSEMBLE  address, u16 count -> u16 n {address, u8 length, bytes, str text}
 *   TRANSLATE    address, u8 space -> u8 ok, address
 *   BREAKPOINTS  u16 n {u32 id, u8 kind, u8 access, u8 hit mode, address, u64 length,
 *                       u32 hit count, u16 size, the condition's code, u16 size, the
 *                       trace (rdp_cond.h)} -> (nothing);
 *                replaces the set
 *   HITS         -> u16 n {u32 hits} of the set's breakpoints
 *   GO           u8 goal, u16 n, u8 cpu, n {address, u64 length} -> (nothing)
 *   PAUSE        -> (nothing); a STOPPED event follows if it was running
 *   QUIT         -> (nothing); the emulator ends
 *   INPUT        u16 n {u8 kind, u8 buttons, u16 scancode, i16 dx, i16 dy, u16 width,
 *                u16 height} -> (nothing); the user's keys and mouse (RdpInput), also
 *                while it runs
 * Events:
 *   STOPPED      u8 why (RdpStop), u32 breakpoint id, address, u32 its hits, u8 flags
 *                (bit 0: its condition could not be evaluated)
 *   ENDED        i32 exit code
 *   OUTPUT       bytes (what the program wrote to its console)
 *   MODULE       str name, address (a program loaded there; symbols of its
 *                map count from it); those loaded before the debugger
 *                came are told after HELLO, then STOPPED (ATTACHED) if
 *                the target is stopped
 *   FRAME        (nothing): a new picture is in the shared screen (rdp_screen.h), so the
 *                IDE shows it at once
 *   TRACE        records {u32 size (of the rest), u32 breakpoint id, u32 its hits, what its
 *                trace captured (rdp_cond.h)}: the tracepoints met, the program going on
 */
#ifndef RDP_RDP_WIRE_H
#define RDP_RDP_WIRE_H

#include "core/status.h"
#include "plat/net.h"
#include "rdp/rdp.h"

CORE_EXTERN_C_BEGIN

typedef enum RdpType {
    RDP_HELLO = 1,
    RDP_DESCRIBE,
    RDP_REGISTERS,
    RDP_SET_REGISTER,
    RDP_READ,
    RDP_WRITE,
    RDP_DISASSEMBLE,
    RDP_BREAKPOINTS,
    RDP_GO,
    RDP_PAUSE,
    RDP_QUIT,
    RDP_TRANSLATE,
    RDP_HITS,
    RDP_INPUT,
    RDP_REPLY = 0x80,
    RDP_FAIL,
    RDP_STOPPED = 0x90,
    RDP_ENDED,
    RDP_OUTPUT,
    RDP_MODULE,
    RDP_FRAME,
    RDP_TRACE
} RdpType;

enum {
    RDP_FAIL_UNKNOWN = 1,     /* unknown request */
    RDP_FAIL_MALFORMED,
    RDP_FAIL_REFUSED,         /* the target could not do it */
    RDP_FAIL_RUNNING,         /* only while stopped */
    RDP_FAIL_TOKEN
};

#define RDP_MESSAGE_MAX (4u << 20)
#define RDP_READ_MAX    0x10000u   /* bytes of one range of READ */

/* ---- Building and reading payloads ------------------------------------------ */

typedef struct RdpWriter {
    uint8_t *data;
    size_t   size, capacity;
} RdpWriter;

void rdp_writer_init(RdpWriter *w);
void rdp_writer_fini(RdpWriter *w);
void rdp_writer_clear(RdpWriter *w);
void rdp_put_u8(RdpWriter *w, unsigned v);
void rdp_put_u16(RdpWriter *w, unsigned v);
void rdp_put_u32(RdpWriter *w, uint32_t v);
void rdp_put_u64(RdpWriter *w, uint64_t v);
void rdp_put_bytes(RdpWriter *w, const void *data, size_t size);
void rdp_put_string(RdpWriter *w, const char *text);
void rdp_put_address(RdpWriter *w, const RdpAddress *a);

/* Reads; past the end, values are 0 and `bad` is set. */
typedef struct RdpReader {
    const uint8_t *p;
    size_t         left;
    bool           bad;
} RdpReader;

void     rdp_reader_init(RdpReader *r, const void *data, size_t size);
unsigned rdp_get_u8(RdpReader *r);
unsigned rdp_get_u16(RdpReader *r);
uint32_t rdp_get_u32(RdpReader *r);
uint64_t rdp_get_u64(RdpReader *r);
const uint8_t *rdp_get_bytes(RdpReader *r, size_t size);
/* A string, copied into `out` (cut to `max` - 1 bytes). */
void     rdp_get_string(RdpReader *r, char *out, size_t max);
void     rdp_get_address(RdpReader *r, RdpAddress *a);

/* ---- Messages on a socket ---------------------------------------------------- */

typedef struct RdpConn {
    PlatSocket *socket;
    uint8_t    *buffer;          /* bytes received, not taken yet */
    size_t      size, capacity;
    size_t      taken;           /* the last message's bytes, dropped next time */
} RdpConn;

typedef struct RdpMessage {
    unsigned       type;
    uint32_t       id;
    const uint8_t *payload;      /* valid until the next receive */
    size_t         size;
} RdpMessage;

void rdp_conn_init(RdpConn *c, PlatSocket *socket);   /* takes the socket */
void rdp_conn_fini(RdpConn *c);

CoreStatus rdp_send(RdpConn *c, unsigned type, uint32_t id, const RdpWriter *payload);

/* The next message, waiting up to `timeout_ms` (-1: forever):
 * CORE_STATUS_TIMEOUT when none came, CORE_STATUS_CANCELLED when the other
 * side closed, CORE_STATUS_PARSE_ERROR for a broken stream. */
CoreStatus rdp_receive(RdpConn *c, int timeout_ms, RdpMessage *out);

CORE_EXTERN_C_END

#endif /* RDP_RDP_WIRE_H */
