#include "ui/UISurface.h"

UISurface::UISurface() : _picturePending(false)
{
}

UISurface::~UISurface()
{
}

void UISurface::setPicture(const UIImage &image)
{
    _picture = image;
    _picturePending = true;
}

void UISurface::show(PlatWindow *window, const PlatRect *rects, size_t count)
{
    if (_picturePending) {
        PlatPicture p;
        p.pixels = _picture.pixels;
        p.width = _picture.width;
        p.height = _picture.height;
        p.stride = _picture.stride;
        p.place.x = _pictureAt.x;
        p.place.y = _pictureAt.y;
        p.place.width = _pictureAt.w;
        p.place.height = _pictureAt.h;
        plat_window_set_picture(window, &p);
        _picturePending = false;
    } else if (count == 0) {
        return;
    }
    if (count == 0) {
        static const PlatRect NONE = { 0, 0, 0, 0 };
        rects = &NONE;   /* the picture alone (NULL would be the whole framebuffer) */
    }
    plat_window_present(window, rects, count);
}
