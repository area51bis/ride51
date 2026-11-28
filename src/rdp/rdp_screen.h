/*
 * rdp/rdp_screen.h - An emulator's screen in memory shared with the IDE
 * (D-050, D-051's integrated mode): the emulator draws its pictures there,
 * the IDE's screen panel shows them; neither waits for the other.
 *
 * The memory (plat/shared.h) is a header and three buffers of pixels
 * (0xRRGGBB), each up to max_width x max_height: a triple buffer. The
 * emulator draws into the one it holds and publishes it (its picture's
 * size, the shape a monitor gave it, whether the host's pointer hides);
 * the published one and the one the IDE holds are swapped by one atomic
 * word, so the IDE always takes the newest whole picture, and only when
 * one came (no copy, no lock, no message: polling the word costs
 * nothing).
 *
 * The IDE formats the memory before it starts the emulator (rdp_screen_format), the
 * emulator checks it (rdp_screen_writer_init).
 * Thread-safety: one writer and one reader (any processes).
 */
#ifndef RDP_RDP_SCREEN_H
#define RDP_RDP_SCREEN_H

#include "core/atomic.h"
#include "core/defs.h"

CORE_EXTERN_C_BEGIN

enum {
    RDP_SCREEN_MAX_WIDTH = 1600,    /* the IDE's buffers: every machine's picture fits */
    RDP_SCREEN_MAX_HEIGHT = 1200,
    RDP_SCREEN_POINTER_HIDDEN = 1   /* RdpScreenFrame.flags: the machine shows its own */
};

typedef struct RdpScreenFrame {
    uint32_t width, height;         /* 0: no picture (the machine shows none) */
    uint32_t aspect_w, aspect_h;    /* the shape it is shown in (0: its pixels square) */
    uint32_t flags;
    uint32_t sequence;              /* the writer's count of pictures */
} RdpScreenFrame;

typedef struct RdpScreenHeader {
    uint32_t       magic, version;
    uint32_t       max_width, max_height;
    CoreAtomicI32  state;           /* the buffer between them (bits 0-1), new (bit 2) */
    uint32_t       reserved;
    RdpScreenFrame frames[3];
} RdpScreenHeader;

/* Bytes of the memory for pictures up to `max_width` x `max_height`. */
size_t rdp_screen_bytes(unsigned max_width, unsigned max_height);
/* The IDE: makes the memory (rdp_screen_bytes of them) an empty screen. */
void   rdp_screen_format(void *memory, unsigned max_width, unsigned max_height);

typedef struct RdpScreenWriter {
    RdpScreenHeader *h;
    int              back;          /* the buffer it draws into */
    uint32_t         sequence;
} RdpScreenWriter;

/* The emulator: false if `memory` (`size` bytes) is not a screen. */
bool      rdp_screen_writer_init(RdpScreenWriter *w, void *memory, size_t size);
/* Where to draw a picture of width x height (stride: max_width); NULL if it is too large. */
uint32_t *rdp_screen_back(RdpScreenWriter *w, unsigned width, unsigned height);
unsigned  rdp_screen_stride(const RdpScreenWriter *w);
/* The picture drawn is the newest. */
void      rdp_screen_publish(RdpScreenWriter *w, const RdpScreenFrame *frame);

typedef struct RdpScreenReader {
    RdpScreenHeader *h;
    int              front;         /* the buffer it shows */
} RdpScreenReader;

void rdp_screen_reader_init(RdpScreenReader *r, void *memory);
/* The newest picture if one came since the last (its pixels, stride max_width, until the
 * next take), else NULL. */
const uint32_t *rdp_screen_take(RdpScreenReader *r, RdpScreenFrame *frame);
/* The picture taken last (NULL before one), as take gave it. */
const uint32_t *rdp_screen_current(const RdpScreenReader *r, RdpScreenFrame *frame);

CORE_EXTERN_C_END

#endif /* RDP_RDP_SCREEN_H */
