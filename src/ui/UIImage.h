/*
 * ui/UIImage.h - A picture of pixels that widgets show (an emulator's
 * screen, D-051): UIPainter::drawImage draws it in both styles, scaled to
 * fit an area with the shape it is meant to have, black around it.
 *
 * The pixels are the caller's and must stay valid until the frame is
 * presented (the retro surface draws them then, over the cells it covers).
 * Scaling is by nearest sampling, in 16.16 fixed point, one pass per
 * output row; nothing is allocated.
 */
#ifndef UI_IMAGE_H
#define UI_IMAGE_H

#include "core/defs.h"
#include "ui/UIGeometry.h"

struct UIImage {
    const uint32_t *pixels;   /* 0x00RRGGBB */
    int             width, height;
    int             stride;   /* in pixels */
    /* The shape it is shown with (4:3 for a monitor's picture); 0 x 0:
     * square pixels. */
    int             aspectW, aspectH;

    UIImage() : pixels(NULL), width(0), height(0), stride(0), aspectW(0), aspectH(0) {}
    bool empty() const { return !pixels || width <= 0 || height <= 0; }
};

/* The largest rectangle with the image's shape inside `area`, centred
 * (both in pixels). Empty for an empty image. */
UIRect uiImageFit(const UIImage &image, const UIRect &area);

/* Pixels [x0, x1) of row `y` (coordinates of `picture`'s space) into
 * `row` (the start of that row): the image scaled into `picture`, black
 * outside it. */
void uiImageSpan(const UIImage &image, const UIRect &picture, int y, int x0, int x1,
                 uint32_t *row);

#endif /* UI_IMAGE_H */
