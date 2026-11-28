/*
 * emu/pc/pc_raster.c - A frame drawn as the beam passes.
 */
#include "emu/pc/pc_raster.h"

#include "core/alloc.h"

#include <string.h>

void pc_raster_fini(PcRaster *r)
{
    core_free(r->frame);
    memset(r, 0, sizeof(*r));
}

static void draw_lines(PcRaster *r, PcRasterDraw draw, void *device, int from, int to)
{
    if (from < to) {
        draw(device, r->frame, r->width, from, to);
    }
}

void pc_raster_catch_up(PcRaster *r, int width, int height, uint64_t frame, int y,
                        PcRasterDraw draw, void *device)
{
    if (width != r->width || height != r->height) {
        size_t need = (size_t)width * (size_t)height;
        if (need > r->capacity) {
            core_free(r->frame);
            r->frame = (uint32_t *)core_alloc(need * sizeof(uint32_t));
            r->capacity = need;
        }
        r->width = width;
        r->height = height;
        r->index = frame;
        r->lines = 0;
    }
    if (frame != r->index) {
        draw_lines(r, draw, device, r->lines, height);   /* the rest of the frame before */
        r->index = frame;
        r->lines = 0;
    }
    if (y > height) {
        y = height;
    }
    draw_lines(r, draw, device, r->lines, y);
    if (y > r->lines) {
        r->lines = y;
    }
}

void pc_raster_redraw(PcRaster *r, PcRasterDraw draw, void *device)
{
    draw_lines(r, draw, device, 0, r->height);
}

void pc_raster_render(PcRaster *r, PcRasterDraw draw, void *device, uint32_t *pixels,
                      int stride, int width, int height)
{
    int y, w = width < r->width ? width : r->width;
    draw_lines(r, draw, device, r->lines, r->height);   /* the rest as it is now */
    for (y = 0; y < height; y++) {
        uint32_t *out = pixels + (size_t)y * (size_t)stride;
        int x = 0;
        if (y < r->height) {
            memcpy(out, r->frame + (size_t)y * (size_t)r->width, (size_t)w * sizeof(uint32_t));
            x = w;
        }
        memset(out + x, 0, (size_t)(width - x) * sizeof(uint32_t));
    }
}
