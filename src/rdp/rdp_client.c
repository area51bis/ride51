/*
 * rdp/rdp_client.c - The debugger's side of the debug protocol.
 */
#include "rdp/rdp_client.h"

#include "core/alloc.h"
#include "core/str.h"
#include "rdp/rdp_wire.h"

#include <string.h>

#define NAME_MAX_ 64

typedef struct QueuedEvent {
    RdpEvent event;
    uint8_t *bytes;   /* owned copy of OUTPUT */
} QueuedEvent;

struct RdpClient {
    RdpConn        conn;
    RdpWriter      out;
    uint32_t       next_id;
    int            timeout_ms;
    char           emulator[NAME_MAX_];
    /* the description, owned */
    bool           described;
    RdpDescription desc;
    RdpRegister   *registers;
    RdpFlag       *flags;
    RdpSpace      *spaces;
    RdpField      *fields;
    RdpView       *views;
    RdpPointer    *pointers;
    char          *names;      /* every name, NUL-separated */
    /* events received while waiting for answers */
    QueuedEvent   *queue;
    size_t         queued, queue_capacity;
    uint8_t       *given;      /* the bytes of the last event given */
};

/* ---- Events ------------------------------------------------------------------- */

static void parse_event(const RdpMessage *m, RdpEvent *e)
{
    RdpReader r;
    memset(e, 0, sizeof(*e));
    e->type = m->type;
    rdp_reader_init(&r, m->payload, m->size);
    switch (m->type) {
    case RDP_STOPPED:
        e->why = (RdpStop)rdp_get_u8(&r);
        e->breakpoint = rdp_get_u32(&r);
        rdp_get_address(&r, &e->at);
        e->hits = rdp_get_u32(&r);
        e->condition_error = (rdp_get_u8(&r) & 1) != 0;
        break;
    case RDP_ENDED:
        e->exit_code = (int)(int32_t)rdp_get_u32(&r);
        break;
    case RDP_MODULE:
        rdp_get_string(&r, e->name, sizeof(e->name));
        rdp_get_address(&r, &e->at);
        break;
    default:
        e->bytes = m->payload;
        e->size = m->size;
        break;
    }
}

static void queue_event(RdpClient *c, const RdpMessage *m)
{
    QueuedEvent *q;
    if (c->queued == c->queue_capacity) {
        c->queue_capacity = c->queue_capacity ? c->queue_capacity * 2 : 16;
        c->queue = (QueuedEvent *)core_realloc(c->queue,
                                               c->queue_capacity * sizeof(QueuedEvent));
    }
    q = &c->queue[c->queued++];
    parse_event(m, &q->event);
    q->bytes = NULL;
    if (q->event.size > 0) {
        q->bytes = (uint8_t *)core_alloc(q->event.size);
        memcpy(q->bytes, q->event.bytes, q->event.size);
        q->event.bytes = q->bytes;
    }
}

static CoreStatus lost(CoreStatus status, CoreError *err)
{
    if (status == CORE_STATUS_TIMEOUT) {
        return core_error_set(err, status, "the emulator did not answer in time");
    }
    return core_error_set(err, CORE_STATUS_CANCELLED, "the emulator went away");
}

CoreStatus rdp_client_event(RdpClient *c, int timeout_ms, RdpEvent *out, CoreError *err)
{
    RdpMessage m;
    CoreStatus status;
    core_free(c->given);
    c->given = NULL;
    if (c->queued > 0) {
        *out = c->queue[0].event;
        c->given = c->queue[0].bytes;
        memmove(&c->queue[0], &c->queue[1], (c->queued - 1) * sizeof(QueuedEvent));
        c->queued--;
        return CORE_STATUS_OK;
    }
    for (;;) {
        status = rdp_receive(&c->conn, timeout_ms, &m);
        if (status == CORE_STATUS_TIMEOUT) {
            return status;
        }
        if (status != CORE_STATUS_OK) {
            return lost(status, err);
        }
        if (m.type >= RDP_STOPPED) {
            parse_event(&m, out);
            return CORE_STATUS_OK;   /* OUTPUT bytes stay valid until the next receive */
        }
        /* an answer nobody waits for: dropped */
    }
}

/* ---- Requests ------------------------------------------------------------------ */

/* Sends c->out as `type` and waits for the answer; *reply gets it. */
static CoreStatus request(RdpClient *c, unsigned type, RdpReader *reply, CoreError *err)
{
    uint32_t id = ++c->next_id;
    RdpMessage m;
    CoreStatus status = rdp_send(&c->conn, type, id, &c->out);
    rdp_writer_clear(&c->out);
    if (status != CORE_STATUS_OK) {
        return lost(CORE_STATUS_CANCELLED, err);
    }
    for (;;) {
        status = rdp_receive(&c->conn, c->timeout_ms, &m);
        if (status != CORE_STATUS_OK) {
            return lost(status, err);
        }
        if (m.type >= RDP_STOPPED) {
            queue_event(c, &m);
            continue;
        }
        if (m.id != id) {
            continue;
        }
        rdp_reader_init(reply, m.payload, m.size);
        if (m.type == RDP_FAIL) {
            char why[128];
            unsigned code = rdp_get_u16(reply);
            rdp_get_string(reply, why, sizeof(why));
            return core_error_set(err, CORE_STATUS_ACCESS_DENIED, "the emulator refused (%u): %s",
                                  code, why);
        }
        return CORE_STATUS_OK;
    }
}

CoreStatus rdp_client_connect(uint16_t port, const char *token, RdpClient **out, CoreError *err)
{
    PlatSocket *socket;
    RdpClient *c;
    RdpReader r;
    CoreStatus status = plat_socket_connect(port, &socket, err);
    *out = NULL;
    if (status != CORE_STATUS_OK) {
        return status;
    }
    c = CORE_NEW(RdpClient);
    rdp_conn_init(&c->conn, socket);
    rdp_writer_init(&c->out);
    c->timeout_ms = 5000;
    rdp_put_u16(&c->out, RDP_VERSION);
    rdp_put_string(&c->out, token);
    status = request(c, RDP_HELLO, &r, err);
    if (status == CORE_STATUS_OK && rdp_get_u16(&r) != RDP_VERSION) {
        status = core_error_set(err, CORE_STATUS_UNSUPPORTED,
                                "the emulator speaks another version of the protocol");
    }
    if (status != CORE_STATUS_OK) {
        rdp_client_destroy(c);
        return status;
    }
    rdp_get_string(&r, c->emulator, sizeof(c->emulator));
    *out = c;
    return CORE_STATUS_OK;
}

void rdp_client_destroy(RdpClient *c)
{
    size_t i;
    if (c == NULL) {
        return;
    }
    rdp_conn_fini(&c->conn);
    rdp_writer_fini(&c->out);
    for (i = 0; i < c->queued; i++) {
        core_free(c->queue[i].bytes);
    }
    core_free(c->queue);
    core_free(c->given);
    core_free(c->registers);
    core_free(c->flags);
    core_free(c->spaces);
    core_free(c->fields);
    core_free(c->views);
    core_free(c->pointers);
    core_free(c->names);
    core_free(c);
}

const char *rdp_client_emulator(const RdpClient *c)
{
    return c->emulator;
}

void rdp_client_set_timeout(RdpClient *c, int timeout_ms)
{
    c->timeout_ms = timeout_ms;
}

/* A name of the description: copied into c->names (which keeps growing
 * while the description is read, so offsets are fixed up at the end). */
static size_t take_name(RdpReader *r, CoreStrBuf *names)
{
    char name[NAME_MAX_];
    size_t at = names->len;
    rdp_get_string(r, name, sizeof(name));
    core_strbuf_append(names, name, strlen(name) + 1);
    return at;
}

CoreStatus rdp_client_describe(RdpClient *c, const RdpDescription **out, CoreError *err)
{
    RdpReader r;
    CoreStrBuf names;
    size_t platform, cpu, *at;
    unsigned i, n, total;
    CoreStatus status;
    if (c->described) {
        *out = &c->desc;
        return CORE_STATUS_OK;
    }
    status = request(c, RDP_DESCRIBE, &r, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    core_strbuf_init(&names);
    platform = take_name(&r, &names);
    cpu = take_name(&r, &names);
    c->desc.can = rdp_get_u32(&r);
    n = rdp_get_u16(&r);
    c->registers = (RdpRegister *)core_alloc_zero((n ? n : 1) * sizeof(RdpRegister));
    /* where each name starts: registers, then up to 256 flags, 255 spaces,
     * 256 fields, 255 views and 255 pointers */
    at = (size_t *)core_alloc((n + 1280u) * sizeof(size_t));
    total = 0;
    for (i = 0; i < n && !r.bad; i++) {
        at[total++] = take_name(&r, &names);
        c->registers[i].bits = (uint8_t)rdp_get_u8(&r);
        c->registers[i].kind = (uint8_t)rdp_get_u8(&r);
    }
    c->desc.register_count = n;
    n = rdp_get_u16(&r);
    n = n > 256 ? 256 : n;
    c->flags = (RdpFlag *)core_alloc_zero((n ? n : 1) * sizeof(RdpFlag));
    for (i = 0; i < n && !r.bad; i++) {
        at[total++] = take_name(&r, &names);
        c->flags[i].reg = (uint8_t)rdp_get_u8(&r);
        c->flags[i].bit = (uint8_t)rdp_get_u8(&r);
        c->flags[i].width = (uint8_t)rdp_get_u8(&r);
        c->flags[i].views = (uint8_t)rdp_get_u8(&r);
    }
    c->desc.flag_count = n;
    n = rdp_get_u8(&r);
    c->spaces = (RdpSpace *)core_alloc_zero((n ? n : 1) * sizeof(RdpSpace));
    for (i = 0; i < n && !r.bad; i++) {
        at[total++] = take_name(&r, &names);
        c->spaces[i].segment_bits = (uint8_t)rdp_get_u8(&r);
        c->spaces[i].offset_bits = (uint8_t)rdp_get_u8(&r);
        c->spaces[i].flags = (uint8_t)rdp_get_u8(&r);
        c->spaces[i].segments = rdp_get_u32(&r);
        c->spaces[i].window_bits = (uint8_t)rdp_get_u8(&r);
    }
    c->desc.space_count = n;
    n = rdp_get_u16(&r);
    n = n > 256 ? 256 : n;
    c->fields = (RdpField *)core_alloc_zero((n ? n : 1) * sizeof(RdpField));
    for (i = 0; i < n && !r.bad; i++) {
        at[total++] = take_name(&r, &names);
        c->fields[i].reg = (uint8_t)rdp_get_u8(&r);
        c->fields[i].bit = (uint8_t)rdp_get_u8(&r);
        c->fields[i].width = (uint8_t)rdp_get_u8(&r);
        c->fields[i].views = (uint8_t)rdp_get_u8(&r);
    }
    c->desc.field_count = n;
    n = rdp_get_u8(&r);
    c->views = (RdpView *)core_alloc_zero((n ? n : 1) * sizeof(RdpView));
    for (i = 0; i < n && !r.bad; i++) {
        at[total++] = take_name(&r, &names);
        c->views[i].flag = (uint8_t)rdp_get_u8(&r);
        c->views[i].value = (uint8_t)rdp_get_u8(&r);
        c->views[i].cpu = (uint8_t)rdp_get_u8(&r);
    }
    c->desc.view_count = n;
    n = rdp_get_u8(&r);
    c->pointers = (RdpPointer *)core_alloc_zero((n ? n : 1) * sizeof(RdpPointer));
    for (i = 0; i < n && !r.bad; i++) {
        at[total++] = take_name(&r, &names);
        c->pointers[i].space = (uint8_t)rdp_get_u8(&r);
        c->pointers[i].segment = (uint8_t)rdp_get_u8(&r);
        c->pointers[i].offset = (uint8_t)rdp_get_u8(&r);
        c->pointers[i].kind = (uint8_t)rdp_get_u8(&r);
        c->pointers[i].views = (uint8_t)rdp_get_u8(&r);
        c->pointers[i].base = rdp_get_u32(&r);
    }
    c->desc.pointer_count = n;
    /* the names, now that their buffer stays where it is */
    c->names = core_strbuf_detach(&names);
    c->desc.platform = c->names + platform;
    c->desc.cpu = c->names + cpu;
    total = 0;
    for (i = 0; i < c->desc.register_count; i++) {
        c->registers[i].name = c->names + at[total++];
    }
    for (i = 0; i < c->desc.flag_count; i++) {
        c->flags[i].name = c->names + at[total++];
    }
    for (i = 0; i < c->desc.space_count; i++) {
        c->spaces[i].name = c->names + at[total++];
    }
    for (i = 0; i < c->desc.field_count; i++) {
        c->fields[i].name = c->names + at[total++];
    }
    for (i = 0; i < c->desc.view_count; i++) {
        c->views[i].name = c->names + at[total++];
    }
    for (i = 0; i < c->desc.pointer_count; i++) {
        c->pointers[i].name = c->names + at[total++];
    }
    core_free(at);
    c->desc.registers = c->registers;
    c->desc.flags = c->flags;
    c->desc.spaces = c->spaces;
    c->desc.fields = c->fields;
    c->desc.views = c->views;
    c->desc.pointers = c->pointers;
    if (r.bad) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "a broken description");
    }
    c->described = true;
    *out = &c->desc;
    return CORE_STATUS_OK;
}

CoreStatus rdp_client_registers(RdpClient *c, RdpValue *values, unsigned max, unsigned *count,
                                CoreError *err)
{
    const RdpDescription *d;
    RdpReader r;
    unsigned i, n;
    CoreStatus status = rdp_client_describe(c, &d, err);   /* the widths */
    *count = 0;
    if (status == CORE_STATUS_OK) {
        status = request(c, RDP_REGISTERS, &r, err);
    }
    if (status != CORE_STATUS_OK) {
        return status;
    }
    n = rdp_get_u16(&r);
    for (i = 0; i < n && i < d->register_count; i++) {
        unsigned size = rdp_register_bytes(&d->registers[i]);
        const uint8_t *bytes = rdp_get_bytes(&r, size);
        if (i < max) {
            memset(&values[i], 0, sizeof(values[i]));
            if (bytes != NULL) {
                memcpy(values[i].bytes, bytes, size);
            }
        }
    }
    *count = i < max ? i : max;
    return r.bad ? core_error_set(err, CORE_STATUS_PARSE_ERROR, "broken registers") : status;
}

CoreStatus rdp_client_set_register(RdpClient *c, unsigned index, const RdpValue *value,
                                   RdpAddress *position, CoreError *err)
{
    const RdpDescription *d;
    RdpReader r;
    CoreStatus status = rdp_client_describe(c, &d, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    if (index >= d->register_count) {
        return core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "no register %u", index);
    }
    rdp_put_u16(&c->out, index);
    rdp_put_bytes(&c->out, value->bytes, rdp_register_bytes(&d->registers[index]));
    status = request(c, RDP_SET_REGISTER, &r, err);
    if (status == CORE_STATUS_OK && position != NULL) {
        rdp_get_address(&r, position);
    }
    return status;
}

CoreStatus rdp_client_translate(RdpClient *c, const RdpAddress *from, unsigned space,
                                RdpAddress *out, bool *ok, CoreError *err)
{
    RdpReader r;
    CoreStatus status;
    rdp_put_address(&c->out, from);
    rdp_put_u8(&c->out, space);
    status = request(c, RDP_TRANSLATE, &r, err);
    *ok = false;
    if (status != CORE_STATUS_OK) {
        return status;
    }
    *ok = rdp_get_u8(&r) != 0;
    rdp_get_address(&r, out);
    return r.bad ? core_error_set(err, CORE_STATUS_PARSE_ERROR, "a broken translation") : status;
}

/* A piece of a range of rdp_client_read: at most RDP_READ_MAX bytes from `from`. */
typedef struct ReadPiece {
    unsigned read;
    uint32_t from, size;
} ReadPiece;

enum { READ_BATCH = 1u << 20, READ_PIECES = 1024 };   /* the bytes and pieces of a request */

/* Reads the pieces of one request into their ranges. */
static CoreStatus read_pieces(RdpClient *c, RdpRead *reads, const ReadPiece *pieces,
                              unsigned count, CoreError *err)
{
    RdpReader r;
    unsigned i;
    CoreStatus status;
    rdp_put_u16(&c->out, count);
    for (i = 0; i < count; i++) {
        RdpAddress at = reads[pieces[i].read].at;
        at.offset += pieces[i].from;
        rdp_put_address(&c->out, &at);
        rdp_put_u32(&c->out, pieces[i].size);
    }
    status = request(c, RDP_READ, &r, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    for (i = 0; i < count; i++) {
        RdpRead *to = &reads[pieces[i].read];
        const uint8_t *data;
        bool ok = rdp_get_u8(&r) != 0;
        data = rdp_get_bytes(&r, pieces[i].size);
        to->ok = to->ok && ok && data != NULL;
        if (data != NULL) {
            memcpy(to->out + pieces[i].from, data, pieces[i].size);
        }
    }
    return r.bad ? core_error_set(err, CORE_STATUS_PARSE_ERROR, "a broken read") : status;
}

CoreStatus rdp_client_read(RdpClient *c, RdpRead *reads, unsigned count, CoreError *err)
{
    ReadPiece pieces[READ_PIECES];
    unsigned i, n = 0;
    uint32_t bytes = 0, from;
    CoreStatus status = CORE_STATUS_OK;
    for (i = 0; i < count; i++) {
        reads[i].ok = true;
    }
    for (i = 0; i < count && status == CORE_STATUS_OK; i++) {
        for (from = 0; from < reads[i].size && status == CORE_STATUS_OK; from += RDP_READ_MAX) {
            uint32_t size = CORE_MIN(reads[i].size - from, RDP_READ_MAX);
            if (n == READ_PIECES || bytes + size > READ_BATCH) {
                status = read_pieces(c, reads, pieces, n, err);
                n = 0;
                bytes = 0;
            }
            pieces[n].read = i;
            pieces[n].from = from;
            pieces[n].size = size;
            n++;
            bytes += size;
        }
    }
    if (status == CORE_STATUS_OK && n > 0) {
        status = read_pieces(c, reads, pieces, n, err);
    }
    for (i = 0; i < count && status != CORE_STATUS_OK; i++) {
        reads[i].ok = false;
    }
    return status;
}

CoreStatus rdp_client_write(RdpClient *c, const RdpAddress *at, const void *data, uint32_t size,
                            CoreError *err)
{
    RdpReader r;
    rdp_put_address(&c->out, at);
    rdp_put_u32(&c->out, size);
    rdp_put_bytes(&c->out, data, size);
    return request(c, RDP_WRITE, &r, err);
}

CoreStatus rdp_client_disassemble(RdpClient *c, const RdpAddress *at, RdpInsn *out,
                                  unsigned count, unsigned *got, CoreError *err)
{
    RdpReader r;
    unsigned i, n;
    CoreStatus status;
    rdp_put_address(&c->out, at);
    rdp_put_u16(&c->out, count);
    *got = 0;
    status = request(c, RDP_DISASSEMBLE, &r, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    n = rdp_get_u16(&r);
    for (i = 0; i < n && i < count && !r.bad; i++) {
        const uint8_t *bytes;
        rdp_get_address(&r, &out[i].at);
        out[i].length = (uint8_t)rdp_get_u8(&r);
        out[i].flow = (uint8_t)rdp_get_u8(&r);
        bytes = rdp_get_bytes(&r, out[i].length);
        if (bytes != NULL && out[i].length <= sizeof(out[i].bytes)) {
            memcpy(out[i].bytes, bytes, out[i].length);
        }
        rdp_get_string(&r, out[i].text, sizeof(out[i].text));
    }
    *got = i;
    return r.bad ? core_error_set(err, CORE_STATUS_PARSE_ERROR, "a broken disassembly") : status;
}

CoreStatus rdp_client_set_breakpoints(RdpClient *c, const RdpBreakpoint *list, unsigned count,
                                      CoreError *err)
{
    RdpReader r;
    unsigned i;
    rdp_put_u16(&c->out, count);
    for (i = 0; i < count; i++) {
        const RdpBreak *b = &list[i].b;
        rdp_put_u32(&c->out, list[i].id);
        rdp_put_u8(&c->out, b->kind);
        rdp_put_u8(&c->out, b->access);
        rdp_put_u8(&c->out, b->hit_mode);
        rdp_put_address(&c->out, &b->at);
        rdp_put_u64(&c->out, b->length);
        rdp_put_u32(&c->out, b->hit_count);
        rdp_put_u16(&c->out, b->condition_size);
        if (b->condition_size > 0) {
            rdp_put_bytes(&c->out, b->condition, b->condition_size);
        }
        rdp_put_u16(&c->out, b->trace_size);
        if (b->trace_size > 0) {
            rdp_put_bytes(&c->out, b->trace, b->trace_size);
        }
    }
    return request(c, RDP_BREAKPOINTS, &r, err);
}

CoreStatus rdp_client_hits(RdpClient *c, uint32_t *out, unsigned max, unsigned *count,
                           CoreError *err)
{
    RdpReader r;
    unsigned i, n;
    CoreStatus status = request(c, RDP_HITS, &r, err);
    *count = 0;
    if (status != CORE_STATUS_OK) {
        return status;
    }
    n = rdp_get_u16(&r);
    for (i = 0; i < n; i++) {
        uint32_t hits = rdp_get_u32(&r);
        if (i < max) {
            out[i] = hits;
        }
    }
    *count = n < max ? n : max;
    return r.bad ? core_error_set(err, CORE_STATUS_PARSE_ERROR, "broken hits") : CORE_STATUS_OK;
}

CoreStatus rdp_client_go(RdpClient *c, const RdpGoal *goal, CoreError *err)
{
    RdpReader r;
    unsigned i;
    rdp_put_u8(&c->out, goal->kind);
    rdp_put_u16(&c->out, goal->range_count);
    rdp_put_u8(&c->out, (uint8_t)goal->cpu);
    for (i = 0; i < goal->range_count; i++) {
        rdp_put_address(&c->out, &goal->ranges[i].start);
        rdp_put_u64(&c->out, goal->ranges[i].length);
    }
    return request(c, RDP_GO, &r, err);
}

CoreStatus rdp_client_pause(RdpClient *c, CoreError *err)
{
    RdpReader r;
    return request(c, RDP_PAUSE, &r, err);
}

CoreStatus rdp_client_input(RdpClient *c, const RdpInput *list, unsigned count,
                            CoreError *err)
{
    RdpReader r;
    unsigned  i;
    rdp_put_u16(&c->out, count);
    for (i = 0; i < count; i++) {
        rdp_put_u8(&c->out, list[i].kind);
        rdp_put_u8(&c->out, list[i].buttons);
        rdp_put_u16(&c->out, list[i].scancode);
        rdp_put_u16(&c->out, (uint16_t)list[i].dx);
        rdp_put_u16(&c->out, (uint16_t)list[i].dy);
        rdp_put_u16(&c->out, list[i].width);
        rdp_put_u16(&c->out, list[i].height);
    }
    return request(c, RDP_INPUT, &r, err);
}

CoreStatus rdp_client_quit(RdpClient *c, CoreError *err)
{
    RdpReader r;
    return request(c, RDP_QUIT, &r, err);
}
