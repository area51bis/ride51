/*
 * core/png.c - PNG pictures, written and read, and icon files (see png.h).
 */
#include "core/png.h"

#include "core/alloc.h"
#include "core/checksum.h"
#include "core/bytes.h"
#include "core/deflate.h"
#include "core/inflate.h"

#include <stdlib.h>
#include <string.h>

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

/* A chunk: length, type, data, the CRC of type and data. */
static void chunk(CoreStrBuf *out, const char type[4], const uint8_t *data, size_t size)
{
    uint8_t word[4];
    size_t  start;
    put32(word, (uint32_t)size);
    core_strbuf_append(out, (const char *)word, 4);
    start = out->len;
    core_strbuf_append(out, type, 4);
    if (size > 0) {
        core_strbuf_append(out, (const char *)data, size);
    }
    put32(word, core_crc32(0, out->data + start, size + 4));
    core_strbuf_append(out, (const char *)word, 4);
}

static unsigned paeth(unsigned a, unsigned b, unsigned c)
{
    int p = (int)a + (int)b - (int)c;
    int pa = abs(p - (int)a), pb = abs(p - (int)b), pc = abs(p - (int)c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
}

/* Row `row` (its bytes, `bpp` a pixel) filtered by `filter` into `out`, `above` the row before
 * (zeros for the first); the sum of the filtered bytes as signed values, the smaller the
 * better. */
static unsigned long filter_row(const uint8_t *row, const uint8_t *above, size_t n, size_t bpp,
                                unsigned filter, uint8_t *out)
{
    unsigned long sum = 0;
    size_t i;
    for (i = 0; i < n; i++) {
        unsigned a = i >= bpp ? row[i - bpp] : 0, b = above[i];
        unsigned c = i >= bpp ? above[i - bpp] : 0;
        unsigned predicted;
        switch (filter) {
        case 0:  predicted = 0; break;
        case 1:  predicted = a; break;
        case 2:  predicted = b; break;
        case 3:  predicted = (a + b) / 2; break;
        default: predicted = paeth(a, b, c); break;
        }
        out[i] = (uint8_t)(row[i] - predicted);
        sum += out[i] < 128 ? out[i] : 256u - out[i];
    }
    return sum;
}

/* the pixels as a PNG of `bpp` bytes a pixel: 3 RGB, 4 RGBA (the pixels' alpha) */
static void encode(const uint32_t *pixels, int stride, int width, int height, size_t bpp,
                   CoreStrBuf *out)
{
    static const uint8_t SIGNATURE[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    size_t   n = (size_t)width * bpp;
    uint8_t *rows = (uint8_t *)core_alloc((n + 1) * (size_t)height + 1);
    uint8_t *line = (uint8_t *)core_alloc(n + 1);
    uint8_t *above = (uint8_t *)core_alloc(n + 1);
    uint8_t *best = (uint8_t *)core_alloc(n + 1);
    uint8_t  header[13];
    CoreStrBuf data;
    int x, y;
    core_strbuf_append(out, (const char *)SIGNATURE, sizeof(SIGNATURE));
    put32(header, (uint32_t)width);
    put32(header + 4, (uint32_t)height);
    header[8] = 8;    /* bits per sample */
    header[9] = bpp == 4 ? 6 : 2;   /* RGBA, RGB */
    header[10] = 0;   /* deflate */
    header[11] = 0;   /* adaptive filters */
    header[12] = 0;   /* not interlaced */
    chunk(out, "IHDR", header, sizeof(header));
    memset(above, 0, n + 1);
    for (y = 0; y < height; y++) {
        uint8_t *to = rows + (size_t)y * (n + 1);
        unsigned long least = (unsigned long)-1;
        unsigned f;
        for (x = 0; x < width; x++) {
            uint32_t p = pixels[(size_t)y * (size_t)stride + (size_t)x];
            uint8_t *at = line + (size_t)x * bpp;
            at[0] = (uint8_t)(p >> 16);
            at[1] = (uint8_t)(p >> 8);
            at[2] = (uint8_t)p;
            if (bpp == 4) {
                at[3] = (uint8_t)(p >> 24);
            }
        }
        for (f = 0; f < 5; f++) {
            unsigned long sum = filter_row(line, above, n, bpp, f, best);
            if (sum < least) {
                least = sum;
                to[0] = (uint8_t)f;
                memcpy(to + 1, best, n);
            }
        }
        memcpy(above, line, n);
    }
    core_strbuf_init(&data);
    core_zlib_compress(rows, (n + 1) * (size_t)height, &data);
    chunk(out, "IDAT", (const uint8_t *)data.data, data.len);
    chunk(out, "IEND", NULL, 0);
    core_strbuf_fini(&data);
    core_free(rows);
    core_free(line);
    core_free(above);
    core_free(best);
}

void core_png_encode(const uint32_t *pixels, int stride, int width, int height, CoreStrBuf *out)
{
    encode(pixels, stride, width, height, 3, out);
}

void core_png_encode_rgba(const uint32_t *pixels, int stride, int width, int height,
                          CoreStrBuf *out)
{
    encode(pixels, stride, width, height, 4, out);
}

/* ---- Reading ------------------------------------------------------------ */

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* Samples a pixel has, by color type (0 grey, 2 RGB, 3 palette, 4 grey and alpha, 6 RGBA). */
static int channels_of(unsigned type)
{
    static const int CHANNELS[7] = { 1, 0, 3, 1, 2, 0, 4 };
    return type < 7 ? CHANNELS[type] : 0;
}

/* Undoes each row's filter in place: `rows` holds height rows of 1 + n bytes. */
static bool unfilter(uint8_t *rows, size_t n, int height, size_t bpp)
{
    uint8_t *above = NULL;
    int      y;
    size_t   i;
    for (y = 0; y < height; y++) {
        uint8_t *row = rows + (size_t)y * (n + 1);
        unsigned filter = row[0];
        row++;
        for (i = 0; i < n; i++) {
            unsigned a = i >= bpp ? row[i - bpp] : 0, b = above ? above[i] : 0;
            unsigned c = above && i >= bpp ? above[i - bpp] : 0, predicted;
            switch (filter) {
            case 0:  predicted = 0; break;
            case 1:  predicted = a; break;
            case 2:  predicted = b; break;
            case 3:  predicted = (a + b) / 2; break;
            case 4:  predicted = paeth(a, b, c); break;
            default: return false;
            }
            row[i] = (uint8_t)(row[i] + predicted);
        }
        above = row;
    }
    return true;
}

/* Sample `i` of a row of `depth`-bit samples (1, 2, 4: packed from the byte's top). */
static unsigned sample(const uint8_t *row, size_t i, unsigned depth)
{
    if (depth == 8) {
        return row[i];
    }
    size_t bit = i * depth;
    return (unsigned)(row[bit / 8] >> (8 - depth - bit % 8)) & ((1u << depth) - 1u);
}

CoreStatus core_png_decode(const uint8_t *data, size_t size, CorePicture *out, CoreError *err)
{
    return core_png_decode_palette(data, size, out, NULL, err);
}

CoreStatus core_png_decode_palette(const uint8_t *data, size_t size, CorePicture *out,
                                   CorePngPalette *indexed, CoreError *err)
{
    static const uint8_t SIGNATURE[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    uint32_t   palette[256];
    size_t     pos = 8, idat_size = 0, n = 0, unpacked = 0, i;
    uint8_t   *idat = NULL, *rows = NULL;
    int        width = 0, height = 0, channels = 0, x, y;
    unsigned   type = 0, colors = 0, depth = 8;
    bool       header = false, end = false;
    CoreStatus status = CORE_STATUS_PARSE_ERROR;

    memset(out, 0, sizeof *out);
    if (indexed) {
        memset(indexed, 0, sizeof *indexed);
    }
    for (i = 0; i < 256; i++) {
        palette[i] = 0xFF000000u;
    }
    if (size < 8 || memcmp(data, SIGNATURE, 8) != 0) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "not a PNG picture");
    }
    while (!end) {
        uint32_t       length;
        const uint8_t *type_at, *body;
        if (size - pos < 12 || (length = get32(data + pos)) > size - pos - 12) {
            status = core_error_set(err, CORE_STATUS_PARSE_ERROR, "a PNG picture cut short");
            goto done;
        }
        type_at = data + pos + 4;
        body = type_at + 4;
        if (core_crc32(0, type_at, (size_t)length + 4) != get32(body + length)) {
            status = core_error_set(err, CORE_STATUS_PARSE_ERROR, "a PNG chunk's CRC is wrong");
            goto done;
        }
        if (memcmp(type_at, "IHDR", 4) == 0 && length == 13 && !header) {
            width = (int)get32(body) > 0 ? (int)get32(body) : 0;
            height = (int)get32(body + 4) > 0 ? (int)get32(body + 4) : 0;
            type = body[9];
            depth = body[8];
            channels = channels_of(type);
            if (width == 0 || height == 0 || width > CORE_PNG_MAX_SIDE ||
                height > CORE_PNG_MAX_SIDE || channels == 0 || body[10] != 0 ||
                body[11] != 0 || body[12] != 0 ||
                !(depth == 8 || ((type == 0 || type == 3) && (depth == 1 || depth == 2 ||
                                                              depth == 4)))) {
                status = core_error_set(err, CORE_STATUS_UNSUPPORTED,
                               "a PNG picture of a kind not read (8 bits a sample, or 1, 2, 4 "
                               "a pixel of grey or a palette, at most %dx%d, not interlaced)",
                               (int)CORE_PNG_MAX_SIDE, (int)CORE_PNG_MAX_SIDE);
                goto done;
            }
            header = true;
        } else if (!header) {
            status = core_error_set(err, CORE_STATUS_PARSE_ERROR,
                                    "a PNG picture without its header");
            goto done;
        } else if (memcmp(type_at, "PLTE", 4) == 0 && length % 3 == 0 && length <= 768) {
            colors = length / 3;
            for (i = 0; i < colors; i++) {
                palette[i] = 0xFF000000u | (uint32_t)body[3 * i] << 16 |
                             (uint32_t)body[3 * i + 1] << 8 | body[3 * i + 2];
            }
        } else if (memcmp(type_at, "tRNS", 4) == 0 && type == 3 && length <= colors) {
            for (i = 0; i < length; i++) {
                palette[i] = (palette[i] & 0x00FFFFFFu) | (uint32_t)body[i] << 24;
            }
        } else if (memcmp(type_at, "IDAT", 4) == 0) {
            uint8_t *more = (uint8_t *)core_alloc(idat_size + length + 1);
            if (idat_size > 0) {
                memcpy(more, idat, idat_size);
            }
            memcpy(more + idat_size, body, length);
            core_free(idat);
            idat = more;
            idat_size += length;
        } else if (memcmp(type_at, "IEND", 4) == 0) {
            end = true;
        }
        pos += (size_t)length + 12;
    }
    if (idat == NULL || (type == 3 && colors == 0)) {
        status = core_error_set(err, CORE_STATUS_PARSE_ERROR, "a PNG picture without its pixels");
        goto done;
    }
    n = ((size_t)width * (size_t)channels * depth + 7) / 8;   /* a row's bytes */
    rows = (uint8_t *)core_alloc((n + 1) * (size_t)height);
    if (core_zlib_inflate(idat, idat_size, rows, (n + 1) * (size_t)height, &unpacked, err) !=
            CORE_STATUS_OK ||
        unpacked != (n + 1) * (size_t)height ||
        !unfilter(rows, n, height, depth == 8 ? (size_t)channels : 1u)) {
        status = core_error_set(err, CORE_STATUS_PARSE_ERROR, "a PNG picture's pixels are broken");
        goto done;
    }
    out->pixels = (uint32_t *)core_alloc(sizeof(uint32_t) * (size_t)width * (size_t)height);
    if (indexed && type == 3) {
        memcpy(indexed->colors, palette, sizeof palette);
        indexed->count = (int)colors;
        indexed->indices = (uint8_t *)core_alloc((size_t)width * (size_t)height);
    }
    for (y = 0; y < height; y++) {
        const uint8_t *row = rows + (size_t)y * (n + 1) + 1;
        for (x = 0; x < width; x++) {
            const uint8_t *s = row + (size_t)x * (size_t)channels;
            unsigned       v = sample(row, (size_t)x, depth);   /* grey's or a palette's */
            uint32_t       p;
            switch (type) {
            case 0:  p = 0xFF000000u | (uint32_t)(v * 255u / ((1u << depth) - 1u)) * 0x010101u;
                     break;
            case 2:  p = 0xFF000000u | (uint32_t)s[0] << 16 | (uint32_t)s[1] << 8 | s[2]; break;
            case 3:  p = palette[v];
                     if (indexed) {
                         indexed->indices[(size_t)y * (size_t)width + (size_t)x] = (uint8_t)v;
                     }
                     break;
            case 4:  p = (uint32_t)s[1] << 24 | (uint32_t)s[0] * 0x010101u; break;
            default: p = (uint32_t)s[3] << 24 | (uint32_t)s[0] << 16 | (uint32_t)s[1] << 8 | s[2];
                     break;
            }
            out->pixels[(size_t)y * (size_t)width + (size_t)x] = p;
        }
    }
    out->width = width;
    out->height = height;
    status = CORE_STATUS_OK;
done:
    core_free(idat);
    core_free(rows);
    return status;
}

void core_pictures_free(CorePicture *pictures, size_t count)
{
    size_t i;
    for (i = 0; pictures && i < count; i++) {
        core_free(pictures[i].pixels);
    }
    core_free(pictures);
}

/* An icon file: a directory of 16-byte entries (the last two words: the picture's size and
 * offset), each picture a PNG here. */
CoreStatus core_ico_decode(const uint8_t *data, size_t size, CorePicture **out, size_t *count,
                           CoreError *err)
{
    size_t      n, i;
    CorePicture *pictures;
    *out = NULL;
    *count = 0;
    if (size < 6 || core_get_le16(data) != 0 || core_get_le16(data + 2) != 1 ||
        (n = core_get_le16(data + 4)) == 0 || (size - 6) / 16 < n) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "not an icon file");
    }
    pictures = (CorePicture *)core_alloc_zero(sizeof(CorePicture) * n);
    for (i = 0; i < n; i++) {
        const uint8_t *entry = data + 6 + 16 * i;
        uint32_t       length = core_get_le32(entry + 8), offset = core_get_le32(entry + 12);
        if (offset > size || length > size - offset ||
            core_png_decode(data + offset, length, &pictures[i], err) != CORE_STATUS_OK) {
            core_pictures_free(pictures, n);
            return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                                  "an icon file's picture %u cannot be read (only PNG ones are)",
                                  (unsigned)i + 1);
        }
    }
    *out = pictures;
    *count = n;
    return CORE_STATUS_OK;
}
