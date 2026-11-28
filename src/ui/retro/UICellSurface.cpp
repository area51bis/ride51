#include "ui/retro/UICellSurface.h"

#include <string.h>

UICellSurface::UICellSurface(const UIFont *font, int scale)
    : _font(font), _scale(scale), _painter(&_cells), _marginsPending(false), _lastRedrawn(0)
{
}

void UICellSurface::resize(int widthPx, int heightPx)
{
    _cells.resize(widthPx / unitWidth(), heightPx / unitHeight());
    _marginsPending = true;
}

/* Clears the strips right of and below the cell grid (partial cells do not
 * fit there) and adds them to the frame's dirty rectangles. */
static void clearMargins(const PlatFramebuffer &fb, int gridW, int gridH, CoreArray *dirty)
{
    PlatRect strips[2];
    int i, y;

    strips[0].x = gridW;
    strips[0].y = 0;
    strips[0].width = fb.width - gridW;
    strips[0].height = fb.height;
    strips[1].x = 0;
    strips[1].y = gridH;
    strips[1].width = gridW;
    strips[1].height = fb.height - gridH;
    for (i = 0; i < 2; i++) {
        if (strips[i].width <= 0 || strips[i].height <= 0) {
            continue;
        }
        for (y = strips[i].y; y < strips[i].y + strips[i].height; y++) {
            memset(fb.pixels + (size_t)y * (size_t)fb.stride + strips[i].x, 0,
                   (size_t)strips[i].width * 4);
        }
        core_array_append(dirty, &strips[i]);
    }
}

void UICellSurface::present(PlatWindow *window)
{
    PlatFramebuffer fb = plat_window_framebuffer(window);
    CoreArray dirty;

    core_array_init(&dirty, sizeof(PlatRect));
    _lastRedrawn = _cells.present(fb, *_font, _scale, 0, 0, &dirty);
    if (_marginsPending) {
        clearMargins(fb, _cells.cols() * unitWidth(), _cells.rows() * unitHeight(), &dirty);
        _marginsPending = false;
    }
    if (dirty.count > 0) {
        plat_window_present(window, static_cast<PlatRect *>(dirty.data), dirty.count);
    }
    core_array_fini(&dirty);
}
