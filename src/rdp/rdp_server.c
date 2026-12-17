/*
 * rdp/rdp_server.c - The emulator's side of the debug protocol.
 */
#include "rdp/rdp_server.h"

#include "core/alloc.h"
#include "core/str.h"
#include "rdp/rdp_wire.h"

#include <string.h>

#define MAX_INSNS     256u
#define MAX_BREAKS    4096u
#define MAX_RANGES    256u

struct RdpServer {
    RdpTarget   t;
    PlatSocket *listener;
    RdpConn     conn;
    bool        connected, greeted, running, over;
    char       *name, *token;
    RdpWriter   out;
    uint32_t   *break_ids;
    unsigned    break_count;
    RdpRange    ranges[MAX_RANGES];
    RdpWriter   modules;         /* MODULE payloads, each u32 size first */
    uint8_t    *buffer;          /* RDP_READ_MAX bytes */
    RdpInputFn  input;
    void       *input_user;
    RdpStopFn   on_stop;
    void       *stop_user;
};

RdpServer *rdp_server_create(const RdpTarget *target, PlatSocket *listener, const char *name,
                             const char *token)
{
    RdpServer *s = CORE_NEW(RdpServer);
    s->t = *target;
    s->listener = listener;
    s->name = core_str_dup(name);
    s->token = core_str_dup(token != NULL ? token : "");
    s->buffer = (uint8_t *)core_alloc(RDP_READ_MAX);
    rdp_writer_init(&s->out);
    rdp_writer_init(&s->modules);
    return s;
}

void rdp_server_destroy(RdpServer *s)
{
    if (s == NULL) {
        return;
    }
    if (s->connected) {
        rdp_conn_fini(&s->conn);
    }
    plat_socket_close(s->listener);
    rdp_writer_fini(&s->out);
    rdp_writer_fini(&s->modules);
    core_free(s->break_ids);
    core_free(s->buffer);
    core_free(s->name);
    core_free(s->token);
    core_free(s);
}

static void send_out(RdpServer *s, unsigned type, uint32_t id)
{
    if (rdp_send(&s->conn, type, id, &s->out) != CORE_STATUS_OK) {
        s->over = true;
    }
    rdp_writer_clear(&s->out);
}

static void fail(RdpServer *s, uint32_t id, unsigned code, const char *why)
{
    rdp_writer_clear(&s->out);
    rdp_put_u16(&s->out, code);
    rdp_put_string(&s->out, why);
    send_out(s, RDP_FAIL, id);
}

/* ---- Requests ------------------------------------------------------------------ */

static void describe(RdpServer *s)
{
    const RdpDescription *d = s->t.describe(s->t.user);
    unsigned i;
    rdp_put_string(&s->out, d->platform);
    rdp_put_string(&s->out, d->cpu);
    rdp_put_u32(&s->out, d->can);
    rdp_put_u16(&s->out, d->register_count);
    for (i = 0; i < d->register_count; i++) {
        rdp_put_string(&s->out, d->registers[i].name);
        rdp_put_u8(&s->out, d->registers[i].bits);
        rdp_put_u8(&s->out, d->registers[i].kind);
    }
    rdp_put_u16(&s->out, d->flag_count);
    for (i = 0; i < d->flag_count; i++) {
        rdp_put_string(&s->out, d->flags[i].name);
        rdp_put_u8(&s->out, d->flags[i].reg);
        rdp_put_u8(&s->out, d->flags[i].bit);
        rdp_put_u8(&s->out, d->flags[i].width);
        rdp_put_u8(&s->out, d->flags[i].views);
    }
    rdp_put_u8(&s->out, d->space_count);
    for (i = 0; i < d->space_count; i++) {
        rdp_put_string(&s->out, d->spaces[i].name);
        rdp_put_u8(&s->out, d->spaces[i].segment_bits);
        rdp_put_u8(&s->out, d->spaces[i].offset_bits);
        rdp_put_u8(&s->out, d->spaces[i].flags);
        rdp_put_u32(&s->out, d->spaces[i].segments);
        rdp_put_u8(&s->out, d->spaces[i].window_bits);
    }
    rdp_put_u16(&s->out, d->field_count);
    for (i = 0; i < d->field_count; i++) {
        rdp_put_string(&s->out, d->fields[i].name);
        rdp_put_u8(&s->out, d->fields[i].reg);
        rdp_put_u8(&s->out, d->fields[i].bit);
        rdp_put_u8(&s->out, d->fields[i].width);
        rdp_put_u8(&s->out, d->fields[i].views);
    }
    rdp_put_u8(&s->out, d->view_count);
    for (i = 0; i < d->view_count; i++) {
        rdp_put_string(&s->out, d->views[i].name);
        rdp_put_u8(&s->out, d->views[i].flag);
        rdp_put_u8(&s->out, d->views[i].value);
        rdp_put_u8(&s->out, d->views[i].cpu);
    }
    rdp_put_u8(&s->out, d->pointer_count);
    for (i = 0; i < d->pointer_count; i++) {
        rdp_put_string(&s->out, d->pointers[i].name);
        rdp_put_u8(&s->out, d->pointers[i].space);
        rdp_put_u8(&s->out, d->pointers[i].segment);
        rdp_put_u8(&s->out, d->pointers[i].offset);
        rdp_put_u8(&s->out, d->pointers[i].kind);
        rdp_put_u8(&s->out, d->pointers[i].views);
        rdp_put_u32(&s->out, d->pointers[i].base);
    }
}

#define MAX_REGISTERS 256u

static void registers(RdpServer *s)
{
    const RdpDescription *d = s->t.describe(s->t.user);
    RdpValue values[MAX_REGISTERS];
    unsigned i, n = d->register_count < MAX_REGISTERS ? d->register_count : MAX_REGISTERS;
    memset(values, 0, sizeof(values));
    s->t.read_registers(s->t.user, values);
    rdp_put_u16(&s->out, n);
    for (i = 0; i < n; i++) {
        rdp_put_bytes(&s->out, values[i].bytes, rdp_register_bytes(&d->registers[i]));
    }
}

static bool set_register(RdpServer *s, RdpReader *r)
{
    const RdpDescription *d = s->t.describe(s->t.user);
    unsigned index = rdp_get_u16(r);
    RdpValue value;
    RdpAddress at;
    const uint8_t *bytes;
    if (index >= d->register_count) {
        return false;
    }
    memset(&value, 0, sizeof(value));
    bytes = rdp_get_bytes(r, rdp_register_bytes(&d->registers[index]));
    if (bytes == NULL) {
        return false;
    }
    memcpy(value.bytes, bytes, rdp_register_bytes(&d->registers[index]));
    if (!s->t.write_register(s->t.user, index, &value)) {
        return false;
    }
    s->t.position(s->t.user, &at);   /* a register may move where the next instruction is */
    rdp_put_address(&s->out, &at);
    return true;
}

static void translate(RdpServer *s, RdpReader *r)
{
    RdpAddress from, to;
    unsigned space;
    bool ok;
    rdp_get_address(r, &from);
    space = rdp_get_u8(r);
    memset(&to, 0, sizeof(to));
    ok = !r->bad && s->t.translate(s->t.user, &from, space, &to);
    rdp_put_u8(&s->out, ok ? 1 : 0);
    rdp_put_address(&s->out, &to);
}

static bool read_memory(RdpServer *s, RdpReader *r)
{
    unsigned i, n = rdp_get_u16(r);
    for (i = 0; i < n && !r->bad; i++) {
        RdpAddress at;
        uint32_t size;
        bool ok;
        rdp_get_address(r, &at);
        size = rdp_get_u32(r);
        if (size > RDP_READ_MAX) {
            return false;
        }
        ok = s->t.read_memory(s->t.user, &at, s->buffer, size);
        if (!ok) {
            memset(s->buffer, 0, size);
        }
        rdp_put_u8(&s->out, ok ? 1 : 0);
        rdp_put_bytes(&s->out, s->buffer, size);
    }
    return !r->bad;
}

static void disassemble(RdpServer *s, RdpReader *r)
{
    RdpInsn insns[32];
    RdpAddress at;
    unsigned count, i;
    rdp_get_address(r, &at);
    count = rdp_get_u16(r);
    if (count > MAX_INSNS) {
        count = MAX_INSNS;
    }
    rdp_put_u16(&s->out, 0);   /* the count, set below */
    i = 0;
    while (i < count) {
        unsigned want = count - i < 32 ? count - i : 32;
        unsigned got = s->t.disassemble(s->t.user, &at, insns, want), k;
        for (k = 0; k < got; k++) {
            rdp_put_address(&s->out, &insns[k].at);
            rdp_put_u8(&s->out, insns[k].length);
            rdp_put_u8(&s->out, insns[k].flow);
            rdp_put_bytes(&s->out, insns[k].bytes, insns[k].length);
            rdp_put_string(&s->out, insns[k].text);
        }
        i += got;
        if (got < want || got == 0) {
            break;
        }
        at = insns[got - 1].at;
        at.offset += insns[got - 1].length;
    }
    s->out.data[0] = (uint8_t)i;
    s->out.data[1] = (uint8_t)(i >> 8);
}

static bool breakpoints(RdpServer *s, RdpReader *r)
{
    unsigned i, n = rdp_get_u16(r);
    RdpBreak *list;
    bool ok;
    if (n > MAX_BREAKS) {
        return false;
    }
    list = (RdpBreak *)core_alloc_zero((n ? n : 1) * sizeof(RdpBreak));
    core_free(s->break_ids);
    s->break_ids = (uint32_t *)core_alloc((n ? n : 1) * sizeof(uint32_t));
    for (i = 0; i < n && !r->bad; i++) {
        RdpBreak *b = &list[i];
        s->break_ids[i] = rdp_get_u32(r);
        b->kind = (uint8_t)rdp_get_u8(r);
        b->access = (uint8_t)rdp_get_u8(r);
        b->hit_mode = (uint8_t)rdp_get_u8(r);
        rdp_get_address(r, &b->at);
        b->length = rdp_get_u64(r);
        b->hit_count = rdp_get_u32(r);
        b->condition_size = rdp_get_u16(r);
        b->condition = b->condition_size > 0 ? rdp_get_bytes(r, b->condition_size) : NULL;
        b->trace_size = rdp_get_u16(r);
        b->trace = b->trace_size > 0 ? rdp_get_bytes(r, b->trace_size) : NULL;
        r->bad = r->bad || b->kind > RDP_BREAK_MODE || b->hit_mode > RDP_HITS_MULTIPLE;
    }
    s->break_count = r->bad ? 0 : n;
    ok = !r->bad && s->t.set_breakpoints(s->t.user, list, s->break_count);   /* it copies */
    if (!ok) {
        s->break_count = 0;
    }
    core_free(list);
    return ok;
}

static void hits(RdpServer *s)
{
    uint32_t *counts = (uint32_t *)core_alloc_zero((s->break_count ? s->break_count : 1) *
                                                   sizeof(uint32_t));
    unsigned i;
    s->t.hits(s->t.user, counts, s->break_count);
    rdp_put_u16(&s->out, s->break_count);
    for (i = 0; i < s->break_count; i++) {
        rdp_put_u32(&s->out, counts[i]);
    }
    core_free(counts);
}

static bool go(RdpServer *s, RdpReader *r)
{
    RdpGoal goal;
    unsigned i;
    goal.kind = (RdpGoalKind)rdp_get_u8(r);
    goal.range_count = rdp_get_u16(r);
    goal.cpu = rdp_get_u8(r);
    goal.ranges = s->ranges;
    if (goal.kind > RDP_GO_STEP_RANGE_OVER || goal.range_count > MAX_RANGES ||
        goal.cpu >= rdp_cpu_count(s->t.describe(s->t.user))) {
        return false;
    }
    for (i = 0; i < goal.range_count; i++) {
        rdp_get_address(r, &s->ranges[i].start);
        s->ranges[i].length = rdp_get_u64(r);
    }
    if (r->bad) {
        return false;
    }
    s->t.start(s->t.user, &goal);
    s->running = true;
    return true;
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24);
}

/* The tracepoints the last slice met, as a TRACE event (their indexes as the debugger's ids). */
static void send_traces(RdpServer *s)
{
    size_t size = 0, at = 0;
    const uint8_t *data = s->t.traces != NULL ? s->t.traces(s->t.user, &size) : NULL;
    if (data == NULL || s->over) {
        return;
    }
    rdp_writer_clear(&s->out);
    while (at + 12 <= size) {
        uint32_t n = get_u32(data + at), index = get_u32(data + at + 4);
        if (n < 8 || at + 4 + n > size) {
            break;
        }
        rdp_put_u32(&s->out, n);
        rdp_put_u32(&s->out, index < s->break_count ? s->break_ids[index] : 0);
        rdp_put_bytes(&s->out, data + at + 8, n - 4);
        at += 4 + (size_t)n;
    }
    send_out(s, RDP_TRACE, 0);
}

static void stopped(RdpServer *s, RdpStop why, const RdpStopInfo *info)
{
    RdpAddress at;
    /* The picture first, also the last one of a program that ended (the frames before may
     * be older than what it wrote last, or half drawn). */
    if (s->on_stop != NULL && why != RDP_STOP_ATTACHED) {
        s->on_stop(s->stop_user);
    }
    if (why == RDP_STOP_ENDED) {
        rdp_put_u32(&s->out, (uint32_t)info->exit_code);
        send_out(s, RDP_ENDED, 0);
        return;
    }
    s->t.position(s->t.user, &at);
    rdp_put_u8(&s->out, why);
    rdp_put_u32(&s->out, why == RDP_STOP_BREAK && info->breakpoint >= 0 &&
                                 (unsigned)info->breakpoint < s->break_count
                             ? s->break_ids[info->breakpoint]
                             : 0);
    rdp_put_address(&s->out, &at);
    rdp_put_u32(&s->out, why == RDP_STOP_BREAK ? info->hits : 0);
    rdp_put_u8(&s->out, why == RDP_STOP_BREAK && info->condition_error ? 1 : 0);
    send_out(s, RDP_STOPPED, 0);
}

/* The MODULE events kept, to a debugger that just said hello. */
static void send_modules(RdpServer *s)
{
    size_t at = 0;
    while (at + 4 <= s->modules.size && !s->over) {
        const uint8_t *p = s->modules.data + at;
        uint32_t size = (uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24);
        rdp_writer_clear(&s->out);
        rdp_put_bytes(&s->out, p + 4, size);
        send_out(s, RDP_MODULE, 0);
        at += 4u + size;
    }
}

void rdp_server_module(RdpServer *s, const char *name, const RdpAddress *base)
{
    RdpWriter w;
    rdp_writer_init(&w);
    rdp_put_string(&w, name);
    rdp_put_address(&w, base);
    rdp_put_u32(&s->modules, (uint32_t)w.size);
    rdp_put_bytes(&s->modules, w.data, w.size);
    if (s->connected && s->greeted && !s->over && rdp_send(&s->conn, RDP_MODULE, 0, &w) !=
                                                     CORE_STATUS_OK) {
        s->over = true;
    }
    rdp_writer_fini(&w);
}

void rdp_server_set_input(RdpServer *s, RdpInputFn fn, void *user)
{
    s->input = fn;
    s->input_user = user;
}

void rdp_server_set_on_stop(RdpServer *s, RdpStopFn fn, void *user)
{
    s->on_stop = fn;
    s->stop_user = user;
}

static bool input(RdpServer *s, RdpReader *r)
{
    unsigned i, n = rdp_get_u16(r);
    for (i = 0; i < n && !r->bad; i++) {
        RdpInput in;
        in.kind = (uint8_t)rdp_get_u8(r);
        in.buttons = (uint8_t)rdp_get_u8(r);
        in.scancode = (uint16_t)rdp_get_u16(r);
        in.dx = (int16_t)rdp_get_u16(r);
        in.dy = (int16_t)rdp_get_u16(r);
        in.width = (uint16_t)rdp_get_u16(r);
        in.height = (uint16_t)rdp_get_u16(r);
        if (r->bad || in.kind > RDP_INPUT_BUTTONS || s->input == NULL) {
            return false;
        }
        s->input(s->input_user, &in);
    }
    return !r->bad;
}

/* Requests a running target cannot take. */
static bool needs_stop(unsigned type)
{
    return type == RDP_SET_REGISTER || type == RDP_GO;
}

static void handle(RdpServer *s, const RdpMessage *m)
{
    RdpReader r;
    bool ok = true;
    rdp_reader_init(&r, m->payload, m->size);
    rdp_writer_clear(&s->out);
    if (!s->greeted) {
        char token[128];
        unsigned version = rdp_get_u16(&r);
        rdp_get_string(&r, token, sizeof(token));
        if (m->type != RDP_HELLO || strcmp(token, s->token) != 0 || version != RDP_VERSION) {
            fail(s, m->id, RDP_FAIL_TOKEN, "a debugger must say hello with its token");
            s->over = true;
            return;
        }
        s->greeted = true;
        rdp_put_u16(&s->out, RDP_VERSION);
        rdp_put_string(&s->out, s->name);
        send_out(s, RDP_REPLY, m->id);
        send_modules(s);
        if (!s->running) {
            RdpStopInfo info = { -1, 0, 0, false };
            stopped(s, RDP_STOP_ATTACHED, &info);
        }
        return;
    }
    if (s->running && needs_stop(m->type)) {
        fail(s, m->id, RDP_FAIL_RUNNING, "the program is running");
        return;
    }
    switch (m->type) {
    case RDP_DESCRIBE: describe(s); break;
    case RDP_REGISTERS: registers(s); break;
    case RDP_SET_REGISTER: ok = set_register(s, &r); break;
    case RDP_TRANSLATE: translate(s, &r); break;
    case RDP_READ: ok = read_memory(s, &r); break;
    case RDP_WRITE: {
        RdpAddress at;
        uint32_t size;
        const uint8_t *data;
        rdp_get_address(&r, &at);
        size = rdp_get_u32(&r);
        data = rdp_get_bytes(&r, size);
        ok = data != NULL && s->t.write_memory(s->t.user, &at, data, size);
        break;
    }
    case RDP_DISASSEMBLE: disassemble(s, &r); break;
    case RDP_BREAKPOINTS: ok = breakpoints(s, &r); break;
    case RDP_HITS:        hits(s); break;
    case RDP_INPUT:       ok = input(s, &r); break;
    case RDP_GO: ok = go(s, &r); break;
    case RDP_PAUSE:
        send_out(s, RDP_REPLY, m->id);
        if (s->running) {
            RdpStopInfo info = { -1, 0, 0, false };
            s->running = false;
            s->t.pause(s->t.user);
            stopped(s, RDP_STOP_PAUSE, &info);
        }
        return;
    case RDP_QUIT:
        send_out(s, RDP_REPLY, m->id);
        s->over = true;
        return;
    default:
        fail(s, m->id, RDP_FAIL_UNKNOWN, "unknown request");
        return;
    }
    if (!ok) {
        fail(s, m->id, r.bad ? RDP_FAIL_MALFORMED : RDP_FAIL_REFUSED, "refused");
        return;
    }
    send_out(s, RDP_REPLY, m->id);
}

/* ---- Serving ------------------------------------------------------------------- */

/* Accepts, answers what came (waiting up to `wait` for it), and, while running, runs a slice
 * when `slice`. */
static bool turn(RdpServer *s, int wait_ms, int wait, bool slice)
{
    RdpMessage m;
    CoreStatus status;
    if (s->over) {
        return false;
    }
    if (!s->connected) {
        PlatSocket *socket;
        if (plat_socket_accept(s->listener, wait_ms, &socket, NULL) != CORE_STATUS_OK) {
            return true;
        }
        rdp_conn_init(&s->conn, socket);
        s->connected = true;
        wait = 0;
    }
    while ((status = rdp_receive(&s->conn, wait, &m)) == CORE_STATUS_OK) {
        handle(s, &m);
        if (s->over) {
            return false;
        }
        wait = 0;
    }
    if (status != CORE_STATUS_TIMEOUT) {
        s->over = true;   /* the debugger went away */
        return false;
    }
    if (s->running && slice) {
        RdpStopInfo info = { -1, 0, 0, false };
        RdpStop why = s->t.run(s->t.user, &info);
        send_traces(s);   /* before the stop they came before */
        if (why != RDP_STOP_NONE) {
            s->running = false;
            stopped(s, why, &info);
        }
    }
    return !s->over;
}

bool rdp_server_serve(RdpServer *s, int wait_ms)
{
    return turn(s, wait_ms, s->running ? 0 : wait_ms, true);
}

bool rdp_server_wait(RdpServer *s, int wait_ms)
{
    return turn(s, wait_ms, wait_ms, false);
}

bool rdp_server_running(const RdpServer *s)
{
    return s->running;
}

void rdp_server_frame(RdpServer *s)
{
    RdpWriter w;
    if (!s->connected || !s->greeted || s->over) {
        return;
    }
    rdp_writer_init(&w);
    if (rdp_send(&s->conn, RDP_FRAME, 0, &w) != CORE_STATUS_OK) {
        s->over = true;
    }
    rdp_writer_fini(&w);
}

void rdp_server_output(RdpServer *s, const uint8_t *bytes, size_t count)
{
    RdpWriter w;
    if (!s->connected || !s->greeted || s->over) {
        return;
    }
    rdp_writer_init(&w);
    rdp_put_bytes(&w, bytes, count);
    if (rdp_send(&s->conn, RDP_OUTPUT, 0, &w) != CORE_STATUS_OK) {
        s->over = true;
    }
    rdp_writer_fini(&w);
}
