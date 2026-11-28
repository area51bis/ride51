#include "ui/modern/UIPixelFont.h"

#include "core/alloc.h"
#include "font/faces.h"
#include "font/ttf.h"
#include "ui/UIFontCatalog.h"

#include <math.h>
#include <string.h>

/* The built-in font: capitals on rows 3-12, so the baseline under row 12. */
enum { BUILTIN_BASELINE = 13 };

UIFontMetrics UIPixelFont::builtinMetrics()
{
    UIFontMetrics m;
    m.width = FONT_FACE_WIDTH;
    m.height = FONT_8X16_HEIGHT;
    m.baseline = BUILTIN_BASELINE;
    m.underline = BUILTIN_BASELINE + 1;
    return m;
}

UIPixelFont::UIPixelFont(const UIFont *bitmap, int scale)
    : _bitmap(bitmap), _face(NULL), _size(0), _scale(CORE_MAX(scale, 1)),
      _metrics(builtinMetrics())
{
    init();
}

UIPixelFont::UIPixelFont(const UIFont *bitmap, UIFontFace *face, int size, int scale)
    : _bitmap(bitmap), _face(face), _size(CORE_CLAMP(size, (int)MIN_SIZE, (int)MAX_SIZE)),
      _scale(CORE_MAX(scale, 1))
{
    FontTtfMetrics m;
    float s;
    font_ttf_metrics(face->ttf(), &m);
    s = (float)_size / (float)m.units_per_em;
    _metrics.width = CORE_MAX((int)floorf((float)m.advance * s + 0.5f), 1);
    _metrics.baseline = (int)floorf((float)m.ascender * s + 0.5f);
    _metrics.height = _metrics.baseline + (int)ceilf((float)-m.descender * s);
    _metrics.underline = CORE_MIN(_metrics.baseline + 1, _metrics.height - 1);
    init();
}

void UIPixelFont::init()
{
    core_arena_init(&_arena, 0);
    CORE_VERIFY(_metrics.width * _scale <= 255);   /* UIGlyphCell::ink's bytes */
    _glyphs = static_cast<const UIGlyphCell **>(
        core_alloc_zero(TABLE_SIZE * sizeof(UIGlyphCell *)));
    _replacement = NULL;
    _rasterized = 0;
}

UIPixelFont::~UIPixelFont()
{
    core_free(_glyphs);
    core_arena_fini(&_arena);
}

void UIPixelFont::drawBitmap(uint32_t cp, uint8_t *cell) const
{
    const uint8_t *rows = _bitmap->glyph(cp);
    int w = _metrics.width * _scale, h = _metrics.height * _scale;
    int x0 = (_metrics.width - FONT_FACE_WIDTH) / 2 * _scale;
    int y0 = (_metrics.baseline - BUILTIN_BASELINE) * _scale;
    int row, col, y, x;
    for (row = 0; row < FONT_8X16_HEIGHT; row++) {
        for (col = 0; col < FONT_FACE_WIDTH; col++) {
            if (!(rows[row] & (0x80u >> col))) {
                continue;
            }
            for (y = y0 + row * _scale; y < y0 + (row + 1) * _scale; y++) {
                for (x = x0 + col * _scale; x < x0 + (col + 1) * _scale; x++) {
                    if (x >= 0 && x < w && y >= 0 && y < h) {
                        cell[(size_t)y * (size_t)w + (size_t)x] = 255;
                    }
                }
            }
        }
    }
}

uint8_t *UIPixelFont::newCover() const
{
    size_t w = (size_t)(_metrics.width * _scale), h = (size_t)(_metrics.height * _scale);
    return static_cast<uint8_t *>(core_arena_alloc_zero_aligned(&_arena, w * h, 1));
}

const UIGlyphCell *UIPixelFont::keep(const uint8_t *cover) const
{
    int          w = _metrics.width * _scale, h = _metrics.height * _scale, y;
    UIGlyphCell *cell = static_cast<UIGlyphCell *>(
        core_arena_alloc_aligned(&_arena, sizeof(UIGlyphCell), sizeof(void *)));
    uint8_t     *ink = static_cast<uint8_t *>(core_arena_alloc_aligned(&_arena, 2 * (size_t)h, 1));
    for (y = 0; y < h; y++) {
        const uint8_t *row = cover + (size_t)y * (size_t)w;
        int first = 0, end = w;
        while (first < w && row[first] == 0) {
            first++;
        }
        while (end > first && row[end - 1] == 0) {
            end--;
        }
        ink[2 * y] = (uint8_t)first;
        ink[2 * y + 1] = (uint8_t)end;
    }
    cell->cover = cover;
    cell->ink = ink;
    _rasterized++;
    return cell;
}

const UIGlyphCell *UIPixelFont::make(uint32_t cp) const
{
    bool     slot = cp < TABLE_SIZE;
    uint8_t *cover;

    if (!slot || (!_bitmap->hasGlyph(cp) && !(_face && font_ttf_has_glyph(_face->ttf(), cp)))) {
        if (!_replacement) {
            cover = newCover();
            drawBitmap(0xFFFFFFFFu, cover);   /* the box */
            _replacement = keep(cover);
        }
        if (slot) {
            _glyphs[cp] = _replacement;
        }
        return _replacement;
    }
    cover = newCover();
    if (_face) {
        FontTtfCell c;
        c.width = _metrics.width * _scale;
        c.height = _metrics.height * _scale;
        c.baseline = _metrics.baseline * _scale;
        c.size = (float)(_size * _scale);
        c.hinted = true;
        if (!font_ttf_render(_face->ttf(), &c, cp, cover)) {
            drawBitmap(cp, cover);
        }
    } else {
        drawBitmap(cp, cover);
    }
    _glyphs[cp] = keep(cover);
    return _glyphs[cp];
}
