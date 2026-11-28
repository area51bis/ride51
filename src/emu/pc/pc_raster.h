/*
 * emu/pc/pc_raster.h - A video adapter's frame, drawn line by line as the
 * beam passes (07 §5).
 *
 * The adapters (pc_vga, pc_cga) draw the lines the beam has passed with
 * the registers as they were before any change that alters the picture,
 * so changes in the middle of a frame show where they happened. This is
 * that bookkeeping, apart from what a line looks like: the frame's
 * pixels, which frame it is and how many of its lines are drawn.
 *
 * Ownership: the raster owns its pixels; nothing is allocated unless the
 * picture's size grows.
 */
#ifndef EMU_PC_PC_RASTER_H
#define EMU_PC_PC_RASTER_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef struct PcRaster {
    uint32_t *frame;          /* 0x00RRGGBB, width per row */
    size_t    capacity;       /* pixels */
    int       width, height;
    uint64_t  index;          /* which frame since the start */
    int       lines;          /* lines of it drawn */
} PcRaster;

/* Draws lines [from, to) of the frame with the device's state as now. */
typedef void (*PcRasterDraw)(void *device, uint32_t *frame, int width, int from, int to);

void pc_raster_fini(PcRaster *raster);

/* The beam is in frame `frame` at picture line `y` (height when past the
 * picture) of a picture `width` x `height`: draws what it has passed since
 * the last call (the rest of the previous frame first, if it was left). A
 * new size starts the frame again. */
void pc_raster_catch_up(PcRaster *raster, int width, int height, uint64_t frame, int y,
                        PcRasterDraw draw, void *device);

/* Every line of the frame drawn again as the device is now (a stopped machine: the monitor
 * goes on showing memory and registers as they are, so a debugger's picture of it has no
 * lines of before). Call pc_raster_catch_up first. */
void pc_raster_redraw(PcRaster *raster, PcRasterDraw draw, void *device);

/* The picture now: the lines drawn, the rest drawn as the device is now,
 * copied to `pixels` (`stride` per row) cut or filled with black to
 * `width` x `height`. Call pc_raster_catch_up first. */
void pc_raster_render(PcRaster *raster, PcRasterDraw draw, void *device, uint32_t *pixels,
                      int stride, int width, int height);

/* Whether the frame being drawn is partly drawn (a picture made now
 * would mix the old lines with the new). */
CORE_INLINE bool pc_raster_mixed(const PcRaster *raster, uint64_t frame)
{
    return raster->lines > 0 && frame == raster->index;
}

CORE_EXTERN_C_END

#endif /* EMU_PC_PC_RASTER_H */
