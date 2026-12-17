#include "ui/UIImage.h"

#include "plat/display.h"

UIRect uiImageFit(const UIImage &image, const UIRect &area)
{
    int64_t aw = image.aspectW > 0 && image.aspectH > 0 ? image.aspectW : image.width;
    int64_t ah = image.aspectW > 0 && image.aspectH > 0 ? image.aspectH : image.height;
    int w = area.w, h = area.h;
    if (image.empty() || area.empty()) {
        return UIRect();
    }
    if ((int64_t)w * ah > (int64_t)h * aw) {
        w = (int)((int64_t)h * aw / ah);
    } else {
        h = (int)((int64_t)w * ah / aw);
    }
    return UIRect(area.x + (area.w - w) / 2, area.y + (area.h - h) / 2, w, h);
}

static void fill(uint32_t *row, int x0, int x1, UIColor color)
{
    for (int x = x0; x < x1; x++) {
        row[x] = color;
    }
}

void uiImageSpan(const UIImage &image, const UIRect &picture, int y, int x0, int x1,
                 uint32_t *row)
{
    const uint32_t *in;
    uint32_t step, pos;
    int from, to, x;
    if (picture.empty() || y < picture.y || y >= picture.bottom()) {
        fill(row, x0, x1, image.backdrop);
        return;
    }
    from = CORE_MAX(x0, picture.x);
    to = CORE_MIN(x1, picture.right());
    fill(row, x0, CORE_MIN(x1, picture.x), image.backdrop);
    fill(row, CORE_MAX(x0, picture.right()), x1, image.backdrop);
    if (from >= to) {
        return;
    }
    if (image.gpu) {
        fill(row, from, to, PLAT_PICTURE_HOLE);
        if (image.placed != NULL) {
            *image.placed = picture;
        }
        return;
    }
    in = image.pixels + (size_t)((int64_t)(y - picture.y) * image.height / picture.h) *
                            (size_t)image.stride;
    step = (uint32_t)(((uint64_t)image.width << 16) / (uint32_t)picture.w);
    pos = (uint32_t)(from - picture.x) * step + step / 2;
    for (x = from; x < to; x++, pos += step) {
        row[x] = in[pos >> 16];
    }
}
