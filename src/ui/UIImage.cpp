#include "ui/UIImage.h"

#include <string.h>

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

static void black(uint32_t *row, int x0, int x1)
{
    if (x1 > x0) {
        memset(row + x0, 0, (size_t)(x1 - x0) * sizeof(uint32_t));
    }
}

void uiImageSpan(const UIImage &image, const UIRect &picture, int y, int x0, int x1,
                 uint32_t *row)
{
    const uint32_t *in;
    uint32_t step, pos;
    int from, to, x;
    if (picture.empty() || y < picture.y || y >= picture.bottom()) {
        black(row, x0, x1);
        return;
    }
    from = CORE_MAX(x0, picture.x);
    to = CORE_MIN(x1, picture.right());
    black(row, x0, CORE_MIN(x1, picture.x));
    black(row, CORE_MAX(x0, picture.right()), x1);
    if (from >= to) {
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
