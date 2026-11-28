#include "ui/modern/UIPixelSurface.h"

#include "core/alloc.h"
#include "core/array.h"

#include <string.h>

UIPixelSurface::UIPixelSurface(const UIPixelFont *font)
    : _font(font), _scale(font->scale()), _unitsW(0), _unitsH(0), _pixels(NULL),
      _marginsPending(false)
{
}

UIPixelSurface::~UIPixelSurface()
{
    core_free(_pixels);
}

void UIPixelSurface::resize(int widthPx, int heightPx)
{
    size_t count;
    _unitsW = CORE_MAX(widthPx / _scale, 0);
    _unitsH = CORE_MAX(heightPx / _scale, 0);
    count = (size_t)width() * (size_t)height();
    core_free(_pixels);
    _pixels = static_cast<uint32_t *>(core_alloc_zero(count > 0 ? count * sizeof(uint32_t) : 4));
    _painter.setTarget(_pixels, width(), height(), width(), _font);
    _painter.painted().clear();
    _marginsPending = true;
}

/* Appends `r` (physical pixels) to the present list, clipped to the window. */
static void addRect(CoreArray *rects, int x, int y, int w, int h, const PlatFramebuffer &fb)
{
    PlatRect r;
    int x1 = CORE_MIN(x + w, fb.width), y1 = CORE_MIN(y + h, fb.height);
    r.x = CORE_MAX(x, 0);
    r.y = CORE_MAX(y, 0);
    r.width = x1 - r.x;
    r.height = y1 - r.y;
    if (r.width > 0 && r.height > 0) {
        core_array_append(rects, &r);
    }
}

void UIPixelSurface::present(PlatWindow *window)
{
    PlatFramebuffer fb = plat_window_framebuffer(window);
    UIDamage &painted = _painter.painted();
    CoreArray rects;
    int i, y, w = width(), h = height();

    core_array_init(&rects, sizeof(PlatRect));
    for (i = 0; i < painted.count(); i++) {
        const UIRect &u = painted.rect(i);
        addRect(&rects, u.x * _scale, u.y * _scale, u.w * _scale, u.h * _scale, fb);
    }
    painted.clear();
    for (i = 0; i < (int)rects.count; i++) {
        const PlatRect *r = CORE_ARRAY_AT(&rects, PlatRect, (size_t)i);
        int x1 = CORE_MIN(r->x + r->width, w), y1 = CORE_MIN(r->y + r->height, h);
        for (y = r->y; y < y1; y++) {
            if (x1 > r->x) {
                memcpy(fb.pixels + (size_t)y * (size_t)fb.stride + r->x,
                       _pixels + (size_t)y * (size_t)w + r->x,
                       (size_t)(x1 - r->x) * sizeof(uint32_t));
            }
        }
    }
    if (_marginsPending) {
        /* The strips beyond whole units (right, then bottom). */
        for (y = 0; y < fb.height; y++) {
            int from = y < h ? CORE_MIN(w, fb.width) : 0;
            if (fb.width > from) {
                memset(fb.pixels + (size_t)y * (size_t)fb.stride + from, 0,
                       (size_t)(fb.width - from) * sizeof(uint32_t));
            }
        }
        addRect(&rects, w, 0, fb.width - w, fb.height, fb);
        addRect(&rects, 0, h, w, fb.height - h, fb);
        _marginsPending = false;
    }
    if (rects.count > 0) {
        plat_window_present(window, static_cast<PlatRect *>(rects.data), rects.count);
    }
    core_array_fini(&rects);
}
