/*
 * rdp/rdp_screen.c - The screen's triple buffer (see rdp_screen.h).
 */
#include "rdp/rdp_screen.h"

#include <string.h>

#define MAGIC   0x52445353u   /* "SSDR" */
#define VERSION 1u
#define FRESH   4

static size_t header_bytes(void)
{
    return (sizeof(RdpScreenHeader) + 63u) & ~(size_t)63u;
}

static size_t buffer_bytes(unsigned max_width, unsigned max_height)
{
    return (size_t)max_width * max_height * 4u;
}

size_t rdp_screen_bytes(unsigned max_width, unsigned max_height)
{
    return header_bytes() + 3u * buffer_bytes(max_width, max_height);
}

void rdp_screen_format(void *memory, unsigned max_width, unsigned max_height)
{
    RdpScreenHeader *h = (RdpScreenHeader *)memory;
    memset(h, 0, sizeof(*h));
    h->max_width = max_width;
    h->max_height = max_height;
    h->version = VERSION;
    core_atomic_store_i32(&h->state, 1);   /* the writer holds 0, the reader 2 */
    /* (the emulator starts after: no fence needed) */
    h->magic = MAGIC;
}

static uint32_t *pixels(const RdpScreenHeader *h, int buffer)
{
    return (uint32_t *)(void *)((uint8_t *)h + header_bytes() +
                        (size_t)buffer * buffer_bytes(h->max_width, h->max_height));
}

bool rdp_screen_writer_init(RdpScreenWriter *w, void *memory, size_t size)
{
    RdpScreenHeader *h = (RdpScreenHeader *)memory;
    memset(w, 0, sizeof(*w));
    if (size < header_bytes() || h->magic != MAGIC || h->version != VERSION ||
        size < rdp_screen_bytes(h->max_width, h->max_height)) {
        return false;
    }
    w->h = h;
    w->back = 0;
    return true;
}

uint32_t *rdp_screen_back(RdpScreenWriter *w, unsigned width, unsigned height)
{
    return width <= w->h->max_width && height <= w->h->max_height ? pixels(w->h, w->back)
                                                                  : NULL;
}

unsigned rdp_screen_stride(const RdpScreenWriter *w)
{
    return w->h->max_width;
}

void rdp_screen_publish(RdpScreenWriter *w, const RdpScreenFrame *frame)
{
    RdpScreenFrame *f = &w->h->frames[w->back];
    *f = *frame;
    f->sequence = ++w->sequence;
    w->back = core_atomic_exchange_i32(&w->h->state, w->back | FRESH) & 3;
}

void rdp_screen_reader_init(RdpScreenReader *r, void *memory)
{
    r->h = (RdpScreenHeader *)memory;
    r->front = 2;
}

const uint32_t *rdp_screen_take(RdpScreenReader *r, RdpScreenFrame *frame)
{
    if (!(core_atomic_load_i32(&r->h->state) & FRESH)) {
        return NULL;
    }
    r->front = core_atomic_exchange_i32(&r->h->state, r->front) & 3;
    return rdp_screen_current(r, frame);
}

const uint32_t *rdp_screen_current(const RdpScreenReader *r, RdpScreenFrame *frame)
{
    *frame = r->h->frames[r->front];
    return frame->sequence != 0 ? pixels(r->h, r->front) : NULL;
}
