#include "ui/retro/UICellBuffer.h"

#include "core/alloc.h"

/* A cell value that never occurs in practice: marks "unknown on screen". */
static const uint32_t INVALID_CHAR = 0xFFFFFFFFu;

UICellBuffer::UICellBuffer() : _cols(0), _rows(0), _cells(NULL), _shown(NULL)
{
    core_array_init(&_images, sizeof(Image));
}

UICellBuffer::~UICellBuffer()
{
    core_array_fini(&_images);
    core_free(_cells);
    core_free(_shown);
}

void UICellBuffer::resize(int cols, int rows)
{
    size_t count = (size_t)CORE_MAX(cols, 0) * (size_t)CORE_MAX(rows, 0);
    size_t i;

    core_free(_cells);
    core_free(_shown);
    _cols = CORE_MAX(cols, 0);
    _rows = CORE_MAX(rows, 0);
    _cells = static_cast<UICell *>(core_alloc_array_at(count, sizeof(UICell), false, __FILE__,
                                                       __LINE__));
    _shown = static_cast<UICell *>(core_alloc_array_at(count, sizeof(UICell), false, __FILE__,
                                                       __LINE__));
    for (i = 0; i < count; i++) {
        _cells[i].ch = ' ';
        _cells[i].fg = 0;
        _cells[i].bg = 0;
        _cells[i].icon = NULL;
        _shown[i].icon = NULL;
    }
    core_array_clear(&_images);
    invalidateScreen();
}

void UICellBuffer::addImage(const UIRect &area, const UIRect &clip, const UIImage &image)
{
    Image *m = NULL;
    size_t i;
    for (i = 0; i < _images.count && !m; i++) {
        Image *k = CORE_ARRAY_AT(&_images, Image, i);
        m = k->area == area ? k : NULL;
    }
    if (m) {
        m->clip = m->clip.united(clip);
    } else {
        m = static_cast<Image *>(core_array_push(&_images));
        m->area = area;
        m->clip = clip;
    }
    m->image = image;
}

/* The images over their cells: each run of image cells of a row of
 * cells, row of pixels by row of pixels. */
void UICellBuffer::presentImages(const PlatFramebuffer &fb, int cw, int ch, int originX,
                                 int originY, CoreArray *dirty)
{
    size_t i;
    for (i = 0; i < _images.count; i++) {
        const Image *m = CORE_ARRAY_AT(&_images, Image, i);
        UIRect clip = m->clip.intersection(bounds());
        UIRect picture = uiImageFit(m->image, UIRect(originX + m->area.x * cw,
                                                     originY + m->area.y * ch,
                                                     m->area.w * cw, m->area.h * ch));
        int x, y, py;
        for (y = clip.y; y < clip.bottom(); y++) {
            const UICell *want = _cells + (size_t)y * (size_t)_cols;
            for (x = clip.x; x < clip.right();) {
                int start = x, x0, x1;
                PlatRect *r;
                if (want[x].ch != IMAGE_CHAR) {
                    x++;
                    continue;
                }
                while (x < clip.right() && want[x].ch == IMAGE_CHAR) {
                    x++;
                }
                x0 = originX + start * cw;
                x1 = CORE_MIN(originX + x * cw, fb.width);
                for (py = originY + y * ch; py < originY + (y + 1) * ch && py < fb.height;
                     py++) {
                    uiImageSpan(m->image, picture, py, x0, x1,
                                fb.pixels + (size_t)py * (size_t)fb.stride);
                }
                r = static_cast<PlatRect *>(core_array_push(dirty));
                r->x = x0;
                r->y = originY + y * ch;
                r->width = x1 - x0;
                r->height = ch;
            }
        }
    }
    core_array_clear(&_images);
}

void UICellBuffer::invalidateScreen()
{
    size_t count = (size_t)_cols * (size_t)_rows, i;
    for (i = 0; i < count; i++) {
        _shown[i].ch = INVALID_CHAR;
    }
}

/* An icon as a cell's rows: centred, what does not fit left out. */
void UICellBuffer::iconRows(const UIMask &icon, int cellW, int cellH, uint8_t *rows)
{
    int left = (cellW - icon.width) / 2, top = (cellH - icon.height) / 2;
    for (int y = 0; y < cellH; y++) {
        int      from = y - top;
        uint16_t bits = from >= 0 && from < icon.height ? icon.rows[from] : 0;
        rows[y] = (uint8_t)((left >= 0 ? bits >> (8 + left) : bits << -left >> 8) & 0xFF);
    }
}

size_t UICellBuffer::present(const PlatFramebuffer &fb, const UIFont &font, int scale,
                             int originX, int originY, CoreArray *dirty)
{
    const int cw = font.cellWidth() * scale, ch = font.cellHeight() * scale;
    size_t redrawn = 0;
    int x, y;

    for (y = 0; y < _rows; y++) {
        const UICell *want = _cells + (size_t)y * (size_t)_cols;
        UICell *have = _shown + (size_t)y * (size_t)_cols;
        int runStart = -1;

        for (x = 0; x <= _cols; x++) {
            bool changed = x < _cols && want[x] != have[x];
            if (changed) {
                if (want[x].icon != NULL) {
                    uint8_t rows[16];
                    iconRows(*want[x].icon, font.cellWidth(), font.cellHeight(), rows);
                    UIFont::drawRows(fb, originX + x * cw, originY + y * ch, scale, rows,
                                     want[x].fg, want[x].bg);
                } else if (want[x].ch != IMAGE_CHAR) {   /* images: after the characters */
                    font.draw(fb, originX + x * cw, originY + y * ch, scale, want[x].ch,
                              want[x].fg, want[x].bg);
                }
                have[x] = want[x];
                redrawn++;
                if (runStart < 0) {
                    runStart = x;
                }
            } else if (runStart >= 0) {
                PlatRect *r = static_cast<PlatRect *>(core_array_push(dirty));
                r->x = originX + runStart * cw;
                r->y = originY + y * ch;
                r->width = (x - runStart) * cw;
                r->height = ch;
                runStart = -1;
            }
        }
    }
    presentImages(fb, cw, ch, originX, originY, dirty);
    return redrawn;
}
