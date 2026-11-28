#include "ui/modern/UIPixelPainter.h"

#include "core/str.h"

#include <math.h>
#include <string.h>

/* ---- Pixel helpers ----------------------------------------------------- */

/* Mixes `s` into `d` with weight a (0..256). */
static inline uint32_t mix(uint32_t d, uint32_t s, uint32_t a)
{
    uint32_t rb = (((s & 0xFF00FFu) * a + (d & 0xFF00FFu) * (256u - a)) >> 8) & 0xFF00FFu;
    uint32_t g = (((s & 0x00FF00u) * a + (d & 0x00FF00u) * (256u - a)) >> 8) & 0x00FF00u;
    return rb | g;
}

/* 0..255 -> 0..256, so 255 is fully opaque. */
static inline int weight(int alpha)
{
    alpha = CORE_CLAMP(alpha, 0, 255);
    return alpha + (alpha >> 7);
}

/* Coverage (0..256) of the physical pixel (px, py) by the box
 * [x0, x1) x [y0, y1) with rounded corners of radius r: exact inside the
 * straight parts, antialiased on the arcs. */
static int coverage(int px, int py, int x0, int y0, int x1, int y1, int r)
{
    float fx, fy, cx, cy, d, c;
    if (px < x0 || py < y0 || px >= x1 || py >= y1) {
        return 0;
    }
    if (r <= 0 || (px >= x0 + r && px < x1 - r) || (py >= y0 + r && py < y1 - r)) {
        return 256;
    }
    fx = (float)px + 0.5f;
    fy = (float)py + 0.5f;
    cx = (float)(px < x0 + r ? x0 + r : x1 - r);
    cy = (float)(py < y0 + r ? y0 + r : y1 - r);
    d = sqrtf((fx - cx) * (fx - cx) + (fy - cy) * (fy - cy));
    c = (float)r - d + 0.5f;
    return c <= 0.0f ? 0 : c >= 1.0f ? 256 : (int)(c * 256.0f);
}

/* Fills [x0, x1) x [y0, y1) of a buffer: the first row by stores, the
 * others copied from it. */
static void fillBox(uint32_t *pixels, int stride, int x0, int y0, int x1, int y1, uint32_t c)
{
    int x, y;
    uint32_t *first;
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    first = pixels + (size_t)y0 * (size_t)stride + x0;
    for (x = 0; x < x1 - x0; x++) {
        first[x] = c;
    }
    for (y = y0 + 1; y < y1; y++) {
        memcpy(pixels + (size_t)y * (size_t)stride + x0, first, (size_t)(x1 - x0) * 4);
    }
}

/* Radius limited to half the shorter side. */
static int fitRadius(int r, int w, int h)
{
    return CORE_MAX(CORE_MIN(r, CORE_MIN(w, h) / 2), 0);
}

/* ---- Painter ----------------------------------------------------------- */

UIPixelPainter::UIPixelPainter()
    : UIPainter(UI_PAINTER_PIXELS), _pixels(NULL), _width(0), _height(0), _stride(0),
      _scale(1), _font(NULL)
{
}

void UIPixelPainter::setTarget(uint32_t *pixels, int width, int height, int stride,
                               const UIPixelFont *font)
{
    _pixels = pixels;
    _width = width;
    _height = height;
    _stride = stride;
    _scale = font->scale();
    _font = font;
}

void UIPixelPainter::begin(const UIRect &surfaceClip)
{
    _painted.add(surfaceClip);
    UIPainter::begin(surfaceClip);
}

void UIPixelPainter::physClip(int *x0, int *y0, int *x1, int *y1) const
{
    const UIRect &c = top().clip;
    *x0 = CORE_MAX(c.x * _scale, 0);
    *y0 = CORE_MAX(c.y * _scale, 0);
    *x1 = CORE_MIN(c.right() * _scale, _width);
    *y1 = CORE_MIN(c.bottom() * _scale, _height);
}

void UIPixelPainter::toPhys(const UIRect &r, int *x0, int *y0, int *x1, int *y1) const
{
    *x0 = (r.x + top().originX) * _scale;
    *y0 = (r.y + top().originY) * _scale;
    *x1 = *x0 + r.w * _scale;
    *y1 = *y0 + r.h * _scale;
}

void UIPixelPainter::fillRect(const UIRect &r, UIColor color)
{
    int cx0, cy0, cx1, cy1, x0, y0, x1, y1;
    physClip(&cx0, &cy0, &cx1, &cy1);
    toPhys(r, &x0, &y0, &x1, &y1);
    fillBox(_pixels, _stride, CORE_MAX(x0, cx0), CORE_MAX(y0, cy0), CORE_MIN(x1, cx1),
            CORE_MIN(y1, cy1), color);
}

void UIPixelPainter::drawImage(const UIRect &area, const UIImage &image)
{
    int cx0, cy0, cx1, cy1, x0, y0, x1, y1, y;
    UIRect picture;
    physClip(&cx0, &cy0, &cx1, &cy1);
    toPhys(area, &x0, &y0, &x1, &y1);
    picture = uiImageFit(image, UIRect(x0, y0, x1 - x0, y1 - y0));
    x0 = CORE_MAX(x0, cx0);
    y0 = CORE_MAX(y0, cy0);
    x1 = CORE_MIN(x1, cx1);
    y1 = CORE_MIN(y1, cy1);
    for (y = y0; y < y1 && x0 < x1; y++) {
        uiImageSpan(image, picture, y, x0, x1, _pixels + (size_t)y * (size_t)_stride);
    }
}

void UIPixelPainter::blendRect(const UIRect &r, UIColor color, int alpha)
{
    int cx0, cy0, cx1, cy1, x0, y0, x1, y1, x, y;
    uint32_t a = (uint32_t)weight(alpha);
    if (a == 0) {
        return;
    }
    physClip(&cx0, &cy0, &cx1, &cy1);
    toPhys(r, &x0, &y0, &x1, &y1);
    x0 = CORE_MAX(x0, cx0);
    y0 = CORE_MAX(y0, cy0);
    x1 = CORE_MIN(x1, cx1);
    y1 = CORE_MIN(y1, cy1);
    for (y = y0; y < y1; y++) {
        uint32_t *row = _pixels + (size_t)y * (size_t)_stride;
        for (x = x0; x < x1; x++) {
            row[x] = mix(row[x], color, a);
        }
    }
}

void UIPixelPainter::drawGlyphOver(int x, int y, uint32_t cp, UIColor fg)
{
    const UIFontMetrics &m = _font->metrics();
    const UIGlyphCell   *g = _font->glyph(cp);
    int cw = m.width * _scale, ch = m.height * _scale;
    int cx0, cy0, cx1, cy1, px0, py0, y0, y1, py;

    physClip(&cx0, &cy0, &cx1, &cy1);
    px0 = (x + top().originX) * _scale;
    py0 = (y + top().originY) * _scale;
    y0 = CORE_MAX(py0, cy0);
    y1 = CORE_MIN(py0 + ch, cy1);
    for (py = y0; py < y1; py++) {
        int            row = py - py0;
        int            a = CORE_MAX(g->ink[2 * row], cx0 - px0);   /* columns of the cell */
        int            b = CORE_MIN((int)g->ink[2 * row + 1], CORE_MIN(cw, cx1 - px0));
        const uint8_t *cover = g->cover + (size_t)row * (size_t)cw;
        uint32_t      *line = _pixels + (size_t)py * (size_t)_stride;
        for (; a < b; a++) {
            uint32_t c = cover[a];
            if (c == 255) {
                line[px0 + a] = fg;
            } else if (c != 0) {
                line[px0 + a] = mix(line[px0 + a], fg, c + (c >> 7));
            }
        }
    }
}

int UIPixelPainter::drawTextOver(int x, int y, const char *utf8, size_t len, UIColor fg,
                                 int maxChars)
{
    int advance = _font->metrics().width;
    size_t i = 0;
    int n = 0;
    while (i < len && n < maxChars) {
        uint32_t cp;
        i += core_utf8_decode(utf8 + i, len - i, &cp);
        drawGlyphOver(x, y, cp, fg);
        x += advance;
        n++;
    }
    return x;
}

int UIPixelPainter::drawText(int x, int y, const char *utf8, size_t len, UIColor fg, UIColor bg)
{
    const UIFontMetrics &m = _font->metrics();
    int chars = (int)core_utf8_count(utf8, len);
    fillRect(UIRect(x, y, chars * m.width, m.height), bg);
    return drawTextOver(x, y, utf8, len, fg);
}

void UIPixelPainter::paintRoundedRing(int ox0, int oy0, int ox1, int oy1, int orad, int ix0,
                                      int iy0, int ix1, int iy1, int irad, UIColor color,
                                      int alpha)
{
    int cx0, cy0, cx1, cy1, x, y;
    bool inner = ix1 > ix0 && iy1 > iy0;
    int a = weight(alpha);

    if (a == 0) {
        return;
    }
    physClip(&cx0, &cy0, &cx1, &cy1);
    for (y = CORE_MAX(oy0, cy0); y < CORE_MIN(oy1, cy1); y++) {
        uint32_t *row = _pixels + (size_t)y * (size_t)_stride;
        bool cornerRow = y < oy0 + orad || y >= oy1 - orad;
        /* Where the outer box surely covers, and the inner one surely
         * covers (skipped), on this row. */
        int sx0 = cornerRow ? ox0 + orad : ox0, sx1 = cornerRow ? ox1 - orad : ox1;
        int tx0 = 0, tx1 = 0;
        if (inner && y >= iy0 && y < iy1) {
            bool innerCorner = y < iy0 + irad || y >= iy1 - irad;
            tx0 = innerCorner ? ix0 + irad : ix0;
            tx1 = innerCorner ? ix1 - irad : ix1;
        }
        for (x = CORE_MAX(ox0, cx0); x < CORE_MIN(ox1, cx1); x++) {
            int c;
            if (x >= tx0 && x < tx1) {
                x = tx1 - 1;
                continue;
            }
            c = (x >= sx0 && x < sx1) ? 256 : coverage(x, y, ox0, oy0, ox1, oy1, orad);
            if (inner && c > 0) {
                c -= coverage(x, y, ix0, iy0, ix1, iy1, irad);
            }
            if (c <= 0) {
                continue;
            }
            c = c * a >> 8;
            row[x] = c >= 256 ? color : mix(row[x], color, (uint32_t)c);
        }
    }
}

void UIPixelPainter::fillRounded(const UIRect &r, int radius, UIColor color, int alpha)
{
    int x0, y0, x1, y1, rad, cx0, cy0, cx1, cy1;
    if (r.empty()) {
        return;
    }
    toPhys(r, &x0, &y0, &x1, &y1);
    rad = fitRadius(radius, r.w, r.h) * _scale;
    if (alpha < 255) {
        paintRoundedRing(x0, y0, x1, y1, rad, 0, 0, 0, 0, 0, color, alpha);
        return;
    }
    /* Opaque: the rows between the corners in one fill, the corner rows
     * as their arcs (antialiased) and the straight part between them. */
    physClip(&cx0, &cy0, &cx1, &cy1);
    fillBox(_pixels, _stride, CORE_MAX(x0, cx0), CORE_MAX(y0 + rad, cy0), CORE_MIN(x1, cx1),
            CORE_MIN(y1 - rad, cy1), color);
    if (rad > 0) {
        paintCornerRows(x0, y0, x1, y1, rad, y0, y0 + rad, color);
        paintCornerRows(x0, y0, x1, y1, rad, y1 - rad, y1, color);
    }
}

/* Rows [ry0, ry1) of an opaque rounded box: arcs at both ends, solid between. */
void UIPixelPainter::paintCornerRows(int x0, int y0, int x1, int y1, int rad, int ry0, int ry1,
                                     UIColor color)
{
    int cx0, cy0, cx1, cy1, x, y;
    physClip(&cx0, &cy0, &cx1, &cy1);
    for (y = CORE_MAX(ry0, cy0); y < CORE_MIN(ry1, cy1); y++) {
        uint32_t *row = _pixels + (size_t)y * (size_t)_stride;
        int ends[4];
        int k;
        ends[0] = CORE_MAX(x0, cx0);
        ends[1] = CORE_MIN(x0 + rad, cx1);
        ends[2] = CORE_MAX(x1 - rad, cx0);
        ends[3] = CORE_MIN(x1, cx1);
        for (k = 0; k < 4; k += 2) {
            for (x = ends[k]; x < ends[k + 1]; x++) {
                int c = coverage(x, y, x0, y0, x1, y1, rad);
                if (c > 0) {
                    row[x] = c >= 256 ? color : mix(row[x], color, (uint32_t)c);
                }
            }
        }
        for (x = CORE_MAX(x0 + rad, cx0); x < CORE_MIN(x1 - rad, cx1); x++) {
            row[x] = color;
        }
    }
}

void UIPixelPainter::strokeRounded(const UIRect &r, int radius, int width, UIColor color,
                                   int alpha)
{
    int x0, y0, x1, y1, rad, w;
    if (r.empty() || width <= 0) {
        return;
    }
    toPhys(r, &x0, &y0, &x1, &y1);
    rad = fitRadius(radius, r.w, r.h) * _scale;
    w = width * _scale;
    paintRoundedRing(x0, y0, x1, y1, rad, x0 + w, y0 + w, x1 - w, y1 - w, CORE_MAX(rad - w, 0),
                     color, alpha);
}

/* Weight (0..256 * a / 256) of a shadow `d` pixels from the box's edge,
 * fading out over `s` pixels. */
static int shadowWeight(float d, int s, int a)
{
    float t;
    if (d < 0.0f) {
        d = 0.0f;
    }
    t = 1.0f - d / (float)s;
    return t <= 0.0f ? 0 : (int)((float)a * t * t);
}

/* Along the straight edges the weight depends on one distance only (a
 * table, `ramp`); the corners, where it depends on two, are computed per
 * pixel. Both give the same weight for the same distance. Pixels the
 * caster covers completely are skipped by spans. */
void UIPixelPainter::shadow(const UIRect &caster, int radius, int offset, int blur,
                            UIColor color, int alpha)
{
    enum { MAX_RAMP = 32 * 16 };   /* a blur of 32 units at the largest scale */
    int ramp[MAX_RAMP];
    int cx0, cy0, cx1, cy1, fx0, fy0, fx1, fy1, rad, s, d, x, y, i;
    int bx0, by0, bx1, by1;   /* the shadow's box: the caster moved */
    int a = weight(alpha);

    if (caster.empty() || blur <= 0 || a == 0) {
        return;
    }
    physClip(&cx0, &cy0, &cx1, &cy1);
    toPhys(caster, &fx0, &fy0, &fx1, &fy1);
    rad = fitRadius(radius, caster.w, caster.h) * _scale;
    s = CORE_MIN(blur * _scale, (int)MAX_RAMP);
    d = offset * _scale;
    bx0 = fx0 + d;
    by0 = fy0 + d;
    bx1 = fx1 + d;
    by1 = fy1 + d;
    for (i = 0; i < s; i++) {
        ramp[i] = shadowWeight((float)i + 0.5f, s, a);
    }
    for (y = CORE_MAX(by0 - s, cy0); y < CORE_MIN(by1 + s, cy1); y++) {
        uint32_t *row = _pixels + (size_t)y * (size_t)_stride;
        bool cornerRow = y < by0 + rad || y >= by1 - rad;
        float qy = (float)y + 0.5f < (float)(by0 + rad) ? (float)(by0 + rad) - ((float)y + 0.5f)
                 : (float)y + 0.5f > (float)(by1 - rad) ? ((float)y + 0.5f) - (float)(by1 - rad)
                                                        : 0.0f;
        /* The weight of the straight middle part of this row. */
        int middle = y < by0 ? ramp[by0 - 1 - y] : y >= by1 ? ramp[y - by1] : a;
        /* The caster's full span on this row: skipped. */
        int skip0 = 0, skip1 = 0;
        if (y >= fy0 && y < fy1) {
            bool casterCorner = y < fy0 + rad || y >= fy1 - rad;
            skip0 = casterCorner ? fx0 + rad : fx0;
            skip1 = casterCorner ? fx1 - rad : fx1;
        }
        /* Ends (fades and arcs) per pixel; the middle, one weight. */
        {
            int in0 = bx0 + (cornerRow ? rad : 0), in1 = bx1 - (cornerRow ? rad : 0);
            int ends[4];
            int k;
            ends[0] = CORE_MAX(bx0 - s, cx0);
            ends[1] = CORE_MIN(in0, cx1);
            ends[2] = CORE_MAX(in1, cx0);
            ends[3] = CORE_MIN(bx1 + s, cx1);
            for (k = 0; k < 4; k += 2) {
                for (x = ends[k]; x < ends[k + 1]; x++) {
                    int w;
                    if (x >= skip0 && x < skip1) {
                        continue;
                    }
                    if (cornerRow && (x < bx0 + rad || x >= bx1 - rad)) {
                        float fx = (float)x + 0.5f;
                        float qx = fx < (float)(bx0 + rad) ? (float)(bx0 + rad) - fx
                                 : fx - (float)(bx1 - rad);
                        w = shadowWeight(sqrtf(qx * qx + qy * qy) - (float)rad, s, a);
                    } else {
                        w = x < bx0 ? ramp[bx0 - 1 - x] : ramp[x - bx1];
                    }
                    if (w > 0) {
                        row[x] = mix(row[x], color, (uint32_t)w);
                    }
                }
            }
            if (middle > 0) {
                int m0 = CORE_MAX(in0, cx0), m1 = CORE_MIN(in1, cx1);
                for (x = m0; x < CORE_MIN(m1, skip0 > m0 ? skip0 : m0); x++) {
                    row[x] = mix(row[x], color, (uint32_t)middle);
                }
                for (x = CORE_MAX(m0, skip1); x < m1; x++) {
                    row[x] = mix(row[x], color, (uint32_t)middle);
                }
            }
        }
    }
}

void UIPixelPainter::drawMask(int x, int y, const UIMask &mask, UIColor color)
{
    for (int r = 0; r < mask.height; r++) {
        for (int c = 0; c < mask.width; c++) {
            if (mask.rows[r] & (0x8000u >> c)) {
                fillRect(UIRect(x + c, y + r, 1, 1), color);
            }
        }
    }
}
