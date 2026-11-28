/*
 * rdp/rdp_wire.c - Payloads and framing of the debug protocol.
 */
#include "rdp/rdp_wire.h"

#include "core/alloc.h"

#include <string.h>

/* ---- Writer ----------------------------------------------------------------- */

void rdp_writer_init(RdpWriter *w)
{
    memset(w, 0, sizeof(*w));
}

void rdp_writer_fini(RdpWriter *w)
{
    core_free(w->data);
    rdp_writer_init(w);
}

void rdp_writer_clear(RdpWriter *w)
{
    w->size = 0;
}

static uint8_t *room(RdpWriter *w, size_t n)
{
    if (w->size + n > w->capacity) {
        size_t capacity = w->capacity ? w->capacity : 256;
        while (capacity < w->size + n) {
            capacity *= 2;
        }
        w->data = (uint8_t *)core_realloc(w->data, capacity);
        w->capacity = capacity;
    }
    w->size += n;
    return w->data + w->size - n;
}

static void put_le(RdpWriter *w, uint64_t v, unsigned bytes)
{
    uint8_t *p = room(w, bytes);
    unsigned i;
    for (i = 0; i < bytes; i++) {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}

void rdp_put_u8(RdpWriter *w, unsigned v)
{
    put_le(w, v, 1);
}

void rdp_put_u16(RdpWriter *w, unsigned v)
{
    put_le(w, v, 2);
}

void rdp_put_u32(RdpWriter *w, uint32_t v)
{
    put_le(w, v, 4);
}

void rdp_put_u64(RdpWriter *w, uint64_t v)
{
    put_le(w, v, 8);
}

void rdp_put_bytes(RdpWriter *w, const void *data, size_t size)
{
    if (size > 0) {
        memcpy(room(w, size), data, size);
    }
}

void rdp_put_string(RdpWriter *w, const char *text)
{
    size_t n = text != NULL ? strlen(text) : 0;
    if (n > 0xFFFF) {
        n = 0xFFFF;
    }
    rdp_put_u16(w, (unsigned)n);
    rdp_put_bytes(w, text, n);
}

void rdp_put_address(RdpWriter *w, const RdpAddress *a)
{
    rdp_put_u8(w, a->space);
    rdp_put_u32(w, a->segment);
    rdp_put_u64(w, a->offset);
}

/* ---- Reader ----------------------------------------------------------------- */

void rdp_reader_init(RdpReader *r, const void *data, size_t size)
{
    r->p = (const uint8_t *)data;
    r->left = size;
    r->bad = false;
}

const uint8_t *rdp_get_bytes(RdpReader *r, size_t size)
{
    const uint8_t *p = r->p;
    if (size > r->left) {
        r->bad = true;
        r->left = 0;
        return NULL;
    }
    r->p += size;
    r->left -= size;
    return p;
}

static uint64_t get_le(RdpReader *r, unsigned bytes)
{
    const uint8_t *p = rdp_get_bytes(r, bytes);
    uint64_t v = 0;
    unsigned i;
    for (i = 0; p != NULL && i < bytes; i++) {
        v |= (uint64_t)p[i] << (8 * i);
    }
    return v;
}

unsigned rdp_get_u8(RdpReader *r)
{
    return (unsigned)get_le(r, 1);
}

unsigned rdp_get_u16(RdpReader *r)
{
    return (unsigned)get_le(r, 2);
}

uint32_t rdp_get_u32(RdpReader *r)
{
    return (uint32_t)get_le(r, 4);
}

uint64_t rdp_get_u64(RdpReader *r)
{
    return get_le(r, 8);
}

void rdp_get_string(RdpReader *r, char *out, size_t max)
{
    size_t n = rdp_get_u16(r);
    const uint8_t *p = rdp_get_bytes(r, n);
    size_t keep = n < max - 1 ? n : max - 1;
    if (p == NULL) {
        keep = 0;
    } else {
        memcpy(out, p, keep);
    }
    out[keep] = '\0';
}

void rdp_get_address(RdpReader *r, RdpAddress *a)
{
    a->space = (uint8_t)rdp_get_u8(r);
    a->segment = rdp_get_u32(r);
    a->offset = rdp_get_u64(r);
}

/* ---- Connection -------------------------------------------------------------- */

void rdp_conn_init(RdpConn *c, PlatSocket *socket)
{
    memset(c, 0, sizeof(*c));
    c->socket = socket;
}

void rdp_conn_fini(RdpConn *c)
{
    plat_socket_close(c->socket);
    core_free(c->buffer);
    memset(c, 0, sizeof(*c));
}

CoreStatus rdp_send(RdpConn *c, unsigned type, uint32_t id, const RdpWriter *payload)
{
    uint8_t head[10];
    size_t size = payload != NULL ? payload->size : 0;
    uint32_t rest = (uint32_t)(size + 6);
    unsigned i;
    CoreStatus status;
    for (i = 0; i < 4; i++) {
        head[i] = (uint8_t)(rest >> (8 * i));
        head[6 + i] = (uint8_t)(id >> (8 * i));
    }
    head[4] = (uint8_t)type;
    head[5] = (uint8_t)(type >> 8);
    status = plat_socket_send(c->socket, head, sizeof(head), NULL);
    if (status == CORE_STATUS_OK && size > 0) {
        status = plat_socket_send(c->socket, payload->data, size, NULL);
    }
    return status;
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* A whole message in the buffer: its size, or 0. */
static size_t complete(const RdpConn *c)
{
    uint32_t rest;
    if (c->size < 4) {
        return 0;
    }
    rest = le32(c->buffer);
    return c->size - 4 >= rest ? rest + 4u : 0;
}

CoreStatus rdp_receive(RdpConn *c, int timeout_ms, RdpMessage *out)
{
    size_t whole;
    if (c->taken > 0) {
        memmove(c->buffer, c->buffer + c->taken, c->size - c->taken);
        c->size -= c->taken;
        c->taken = 0;
    }
    while ((whole = complete(c)) == 0) {
        size_t got;
        CoreStatus status;
        if (c->size >= 4 && (le32(c->buffer) < 6 || le32(c->buffer) > RDP_MESSAGE_MAX)) {
            return CORE_STATUS_PARSE_ERROR;
        }
        if (c->capacity - c->size < 4096) {
            c->capacity = c->capacity ? c->capacity * 2 : 8192;
            c->buffer = (uint8_t *)core_realloc(c->buffer, c->capacity);
        }
        status = plat_socket_receive(c->socket, c->buffer + c->size, c->capacity - c->size, &got,
                                     timeout_ms, NULL);
        if (status != CORE_STATUS_OK) {
            return status;
        }
        if (got == 0) {
            return CORE_STATUS_CANCELLED;
        }
        c->size += got;
    }
    out->type = (unsigned)(c->buffer[4] | c->buffer[5] << 8);
    out->id = le32(c->buffer + 6);
    out->payload = c->buffer + 10;
    out->size = whole - 10;
    c->taken = whole;
    return CORE_STATUS_OK;
}
