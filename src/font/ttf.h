/*
 * font/ttf.h - TrueType fonts: reading their faces and rasterizing glyphs
 * (D-077).
 *
 * Our own reader and rasterizer, with no library: the IDE's modern style
 * draws text with a monospaced font installed in the system. It reads
 * TrueType outlines (the 'glyf' table: .ttf, .ttc and the .otf files that
 * carry them); CFF outlines are not read (font_ttf_describe says no).
 *
 * Glyphs are rasterized into a cell of whole pixels, as 8-bit coverage
 * (0 = none, 255 = full), with exact area coverage. Hinting is ours and
 * only vertical, like FreeType's "light" mode: the font's heights (the
 * baseline, the x-height, capitals, ascenders, descenders, with their
 * overshoots) and each horizontal stroke (bars, the tops of arches, dots)
 * fall on whole pixels, each stroke at least one pixel thick; horizontally
 * nothing moves, except that the advance is stretched to the cell's width.
 * The font's own instructions (bytecode) are not run.
 *
 * Every read of the file is checked against its size: a broken font
 * renders wrong glyphs or none, never reads outside its data.
 *
 * Ownership: font_ttf_create borrows `data`, which must outlive the font.
 * Thread-safety: a FontTtf renders with scratch buffers of its own: one
 * thread at a time per font. font_ttf_face_count and font_ttf_describe are
 * reentrant.
 */
#ifndef FONT_TTF_H
#define FONT_TTF_H

#include "core/defs.h"
#include "core/status.h"

CORE_EXTERN_C_BEGIN

typedef struct FontTtf FontTtf;

/* Reads `size` bytes of the file at `offset` into `buffer`; false when the
 * file is shorter or cannot be read. */
typedef bool (*FontTtfReadFn)(void *user, uint64_t offset, void *buffer, size_t size);

enum { FONT_TTF_FAMILY_MAX = 64 };

/* What a face is, for choosing one (read from its tables, outlines not
 * touched). */
typedef struct FontTtfDescription {
    char     family[FONT_TTF_FAMILY_MAX];   /* UTF-8; the typographic family */
    uint16_t weight;                        /* 100 to 900; 400 regular */
    bool     italic;
    bool     monospaced;   /* its characters' advances are one (checked on a few:
                            * the font's own flags are not always right) */
} FontTtfDescription;

/* The faces of a file: 1 for a font, n for a collection (.ttc); 0 if it is
 * not a TrueType font. */
uint32_t font_ttf_face_count(FontTtfReadFn read, void *user);

/* Describes face `face`; false if it cannot be used (no TrueType outlines,
 * tables missing or broken). */
bool font_ttf_describe(FontTtfReadFn read, void *user, uint32_t face, FontTtfDescription *out);

/* Opens face `face` of the font file in `data` (borrowed). */
CoreStatus font_ttf_create(const uint8_t *data, size_t size, uint32_t face, FontTtf **out,
                           CoreError *err);
void       font_ttf_destroy(FontTtf *font);

/* In font units. */
typedef struct FontTtfMetrics {
    int units_per_em;
    int ascender;    /* above the baseline (positive) */
    int descender;   /* below it (negative) */
    int advance;     /* of a character: the digit zero's */
} FontTtfMetrics;

void font_ttf_metrics(const FontTtf *font, FontTtfMetrics *out);
bool font_ttf_has_glyph(const FontTtf *font, uint32_t cp);

/* The cell a glyph is rasterized into, in pixels. */
typedef struct FontTtfCell {
    int   width, height;
    int   baseline;   /* rows from the top to the baseline */
    float size;       /* pixels per em (vertically; horizontally the advance
                       * fills `width`) */
    bool  hinted;     /* the heights and strokes on whole pixels */
} FontTtfCell;

/* Rasterizes `cp` into `alpha` (width x height coverage bytes, a row after
 * another). False, and `alpha` untouched, if the font has no glyph for it. */
bool font_ttf_render(FontTtf *font, const FontTtfCell *cell, uint32_t cp, uint8_t *alpha);

CORE_EXTERN_C_END

#endif /* FONT_TTF_H */
