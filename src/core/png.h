/*
 * core/png.h - PNG pictures (our own, D-001), and icon files (.ico) of PNG
 * pictures.
 *
 * Written: 8-bit RGB, no interlacing, each row filtered by the filter that
 * leaves the smallest sum (None, Sub, Up, Average or Paeth, as libpng
 * chooses), the rows compressed by core/deflate. The emulators'
 * screenshots.
 *
 * Read: grey (1, 2, 4 or 8 bits a pixel), grey and alpha, RGB, RGBA (8
 * bits a sample) or a palette (1, 2, 4 or 8 bits a pixel, with tRNS's
 * alpha), not interlaced: what an image program saves for an icon (the
 * applications' icons, D-078) or an indexed picture (imgconv, D-102).
 * Every read is checked; a broken file is an error, never a read past its
 * end.
 *
 * Ownership: nothing is kept; the file is appended to the caller's buffer;
 * the pictures read are the caller's (core_free).
 * Thread-safety: reentrant.
 */
#ifndef CORE_PNG_H
#define CORE_PNG_H

#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

/* 0xRRGGBB pixels (`stride` pixels from one row to the next) as a PNG
 * file, appended to `out`. */
void core_png_encode(const uint32_t *pixels, int stride, int width, int height, CoreStrBuf *out);

/* The same of 0xAARRGGBB pixels, their alpha kept. */
void core_png_encode_rgba(const uint32_t *pixels, int stride, int width, int height,
                          CoreStrBuf *out);

/* The largest picture read: sides of at most this many pixels. */
enum { CORE_PNG_MAX_SIDE = 1024 };

/* A picture read: 0xAARRGGBB pixels, a row after another. */
typedef struct CorePicture {
    uint32_t *pixels;   /* core_alloc'd */
    int       width, height;
} CorePicture;

/* A PNG file's picture. */
CoreStatus core_png_decode(const uint8_t *data, size_t size, CorePicture *out, CoreError *err);

/* A picture of a palette's: its colors (0xAARRGGBB) and each pixel's index, a row after
 * another (count 0 and indices NULL: the picture has no palette). */
typedef struct CorePngPalette {
    uint32_t colors[256];
    int      count;
    uint8_t *indices;   /* core_alloc'd */
} CorePngPalette;

/* The same, and its palette into *palette. */
CoreStatus core_png_decode_palette(const uint8_t *data, size_t size, CorePicture *out,
                                   CorePngPalette *palette, CoreError *err);

/* An icon file's pictures (each a PNG; an icon of BMP pictures is not read), as many as it
 * has, into *out (core_alloc'd, *count of them): free them with core_pictures_free. */
CoreStatus core_ico_decode(const uint8_t *data, size_t size, CorePicture **out, size_t *count,
                           CoreError *err);
void       core_pictures_free(CorePicture *pictures, size_t count);

CORE_EXTERN_C_END

#endif /* CORE_PNG_H */
