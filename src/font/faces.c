/*
 * The bitmap fonts: PSF2 files' glyphs, found by code point.
 */
#include "font/faces.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <stdlib.h>   /* bsearch, qsort */
#include <string.h>

enum {
    PSF2_HEADER = 32,
    PSF2_HAS_UNICODE_TABLE = 1,
    PSF2_SEPARATOR = 0xFF,   /* ends a glyph's code points */
    PSF2_SEQUENCE = 0xFE,    /* starts a sequence of them (a glyph for several: ignored) */
    REPLACEMENT = 0xFFFD
};

/* A code point and its glyph. */
typedef struct FontEntry {
    uint32_t cp;
    uint32_t glyph;
} FontEntry;

typedef struct FontBitmap {
    uint8_t   *glyphs;    /* its height in bytes each */
    FontEntry *entries;   /* by code point */
    size_t     count;
    uint32_t   replacement;
} FontBitmap;

static const struct {
    int         height;
    const char *file;
} FACES[FONT_FACE_COUNT] = {
    { FONT_8X8_HEIGHT, "ride51-8x8.psf" },
    { FONT_8X14_HEIGHT, "ride51-8x14.psf" },
    { FONT_8X16_HEIGHT, "ride51-8x16.psf" },
};

static FontBitmap g_fonts[FONT_FACE_COUNT];

int font_face_height(FontFace face)
{
    return FACES[face].height;
}

const char *font_face_file(FontFace face)
{
    return FACES[face].file;
}

static uint32_t read32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* One UTF-8 character of p[0..end); its length in *len, 0 if invalid. */
static uint32_t decode_utf8(const uint8_t *p, const uint8_t *end, size_t *len)
{
    static const uint32_t MIN[4] = { 0, 0x80, 0x800, 0x10000 };
    uint32_t cp;
    size_t   n, i;
    if (p[0] < 0x80) {
        *len = 1;
        return p[0];
    }
    n = p[0] >= 0xF8 ? 0 : p[0] >= 0xF0 ? 4 : p[0] >= 0xE0 ? 3 : p[0] >= 0xC0 ? 2 : 0;
    *len = 0;
    if (n == 0 || n > 4 || (size_t)(end - p) < n) {
        return 0;
    }
    cp = p[0] & (0x7Fu >> n);
    for (i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            return 0;
        }
        cp = cp << 6 | (p[i] & 0x3Fu);
    }
    if (cp < MIN[n - 1] || cp > 0x10FFFF) {
        return 0;
    }
    *len = n;
    return cp;
}

/* At most how many code points the table from p lists (its lead bytes; at least 1). */
static size_t count_codepoints(const uint8_t *p, const uint8_t *end)
{
    size_t n = 1;
    for (; p < end; p++) {
        n += *p < 0x80 || *p >= 0xC0;
    }
    return n;
}

static int compare_entries(const void *a, const void *b)
{
    uint32_t x = ((const FontEntry *)a)->cp, y = ((const FontEntry *)b)->cp;
    return (x > y) - (x < y);
}

static CoreStatus broken(FontBitmap *f, CoreError *err, const char *why)
{
    core_free(f->glyphs);
    core_free(f->entries);
    return core_error_set(err, CORE_STATUS_PARSE_ERROR, "a PSF2 font: %s", why);
}

CoreStatus font_face_load(FontFace face, const uint8_t *psf, size_t size, CoreError *err)
{
    static const uint8_t MAGIC[4] = { 0x72, 0xB5, 0x4A, 0x86 };
    FontBitmap     f;
    const uint8_t *p, *end = psf + size;
    uint32_t       header, flags, length, charsize, height, width, g;
    size_t         i;

    memset(&f, 0, sizeof f);
    if (size < PSF2_HEADER || memcmp(psf, MAGIC, 4) != 0) {
        return broken(&f, err, "not a PSF2 font");
    }
    header = read32(psf + 8);
    flags = read32(psf + 12);
    length = read32(psf + 16);
    charsize = read32(psf + 20);
    height = read32(psf + 24);
    width = read32(psf + 28);
    if (width != FONT_FACE_WIDTH || height != (uint32_t)FACES[face].height ||
        charsize != height || !(flags & PSF2_HAS_UNICODE_TABLE) || length == 0 ||
        header < PSF2_HEADER || header > size || (size - header) / charsize < length) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "a PSF2 font: not 8x%d glyphs with their code points",
                              FACES[face].height);
    }
    f.glyphs = (uint8_t *)core_alloc((size_t)length * charsize);
    memcpy(f.glyphs, psf + header, (size_t)length * charsize);
    f.entries = (FontEntry *)core_alloc(sizeof(FontEntry) * count_codepoints(
                                            psf + header + (size_t)length * charsize, end));
    p = psf + header + (size_t)length * charsize;
    for (g = 0; g < length; g++) {
        bool sequence = false;
        while (p < end && *p != PSF2_SEPARATOR) {
            size_t   len;
            uint32_t cp;
            if (*p == PSF2_SEQUENCE) {
                sequence = true;
                p++;
                continue;
            }
            cp = decode_utf8(p, end, &len);
            if (len == 0) {
                return broken(&f, err, "a code point is not valid UTF-8");
            }
            if (!sequence) {
                f.entries[f.count].cp = cp;
                f.entries[f.count].glyph = g;
                f.count++;
            }
            p += len;
        }
        if (p == end) {
            return broken(&f, err, "its table of code points is cut short");
        }
        p++;
    }
    qsort(f.entries, f.count, sizeof(FontEntry), compare_entries);
    for (i = 1; i < f.count; i++) {
        if (f.entries[i].cp == f.entries[i - 1].cp) {
            return broken(&f, err, "a code point has two glyphs");
        }
    }
    {
        FontEntry key, *found;
        key.cp = REPLACEMENT;
        found = (FontEntry *)bsearch(&key, f.entries, f.count, sizeof(FontEntry),
                                     compare_entries);
        if (!found) {
            return broken(&f, err, "it has no replacement glyph (U+FFFD)");
        }
        f.replacement = found->glyph;
    }
    core_free(g_fonts[face].glyphs);
    core_free(g_fonts[face].entries);
    g_fonts[face] = f;
    return CORE_STATUS_OK;
}

bool font_face_loaded(FontFace face)
{
    return g_fonts[face].glyphs != NULL;
}

bool font_face_glyph(FontFace face, uint32_t cp, uint8_t *rows)
{
    const FontBitmap *f = &g_fonts[face];
    size_t            height = (size_t)FACES[face].height;
    FontEntry         key;
    FontEntry        *found;
    CORE_VERIFY(f->glyphs != NULL);   /* app_fonts_load first */
    key.cp = cp;
    found = (FontEntry *)bsearch(&key, f->entries, f->count, sizeof(FontEntry),
                                 compare_entries);
    memcpy(rows, f->glyphs + (size_t)(found ? found->glyph : f->replacement) * height, height);
    return found != NULL && cp != REPLACEMENT;
}

size_t font_face_codepoints(FontFace face, uint32_t *out, size_t capacity)
{
    const FontBitmap *f = &g_fonts[face];
    size_t            i, n = 0;
    CORE_VERIFY(f->glyphs != NULL);
    for (i = 0; i < f->count; i++) {
        if (f->entries[i].cp == REPLACEMENT) {
            continue;
        }
        if (n < capacity) {
            out[n] = f->entries[i].cp;
        }
        n++;
    }
    return n;
}
