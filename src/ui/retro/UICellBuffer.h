/*
 * ui/retro/UICellBuffer.h - The retro screen: a grid of character cells (03 §5-6).
 *
 * The UI writes cells into the buffer. present() compares them with what is
 * on screen, rasterizes only the cells that changed, and reports the pixel
 * rectangles to show. An idle screen therefore costs nothing.
 *
 * Images (UIPainter::drawImage): their cells hold IMAGE_CHAR, and the
 * images painted since the last present are drawn over those cells (only
 * those: whatever was painted over an image later, a menu, stays) after
 * the characters. An image painted again over the same area replaces the
 * one recorded.
 *
 * Ownership: owns its two cell arrays. Thread-safety: UI thread only.
 */
#ifndef UI_CELL_BUFFER_H
#define UI_CELL_BUFFER_H

#include "core/array.h"
#include "ui/UIFont.h"
#include "ui/UIGeometry.h"
#include "ui/UIImage.h"
#include "ui/UIMask.h"

/* A character, or an icon (`icon` not NULL: the look's, at most a cell's size, drawn centred in
 * its colors in place of `ch`, D-107). */
struct UICell {
    uint32_t      ch;
    UIColor       fg;
    UIColor       bg;
    const UIMask *icon;

    bool operator==(const UICell &o) const
    {
        return ch == o.ch && fg == o.fg && bg == o.bg && icon == o.icon;
    }
    bool operator!=(const UICell &o) const { return !(*this == o); }
};

class UICellBuffer {
public:
    /* The character of cells covered by an image (not a code point). */
    static const uint32_t IMAGE_CHAR = 0xFFFFFFFEu;

    UICellBuffer();
    ~UICellBuffer();

    /* Sets the grid size. Contents are cleared, and the whole screen will be
     * redrawn on the next present. */
    void resize(int cols, int rows);

    int cols() const { return _cols; }
    int rows() const { return _rows; }
    UIRect bounds() const { return UIRect(0, 0, _cols, _rows); }

    UICell &at(int x, int y) { return _cells[(size_t)y * (size_t)_cols + (size_t)x]; }
    const UICell &at(int x, int y) const { return _cells[(size_t)y * (size_t)_cols + (size_t)x]; }

    /* An image to draw at the next present: `area` (cells) is where it is
     * fitted, `clip` (cells) what of it may be drawn. */
    void addImage(const UIRect &area, const UIRect &clip, const UIImage &image);
    int  imageCount() const { return (int)_images.count; }

    /* Forces every cell to be redrawn (e.g. after the framebuffer was lost). */
    void invalidateScreen();

    /* Rasterizes the changed cells at (originX, originY) in pixels and
     * appends one PlatRect per horizontal run of changed cells to `dirty`
     * (an CoreArray of PlatRect). Returns the number of cells redrawn. */
    size_t present(const PlatFramebuffer &fb, const UIFont &font, int scale, int originX,
                   int originY, CoreArray *dirty);

private:
    int     _cols;
    int     _rows;
    UICell *_cells;   /* what the UI wants on screen */
    UICell *_shown;   /* what is on screen */
    CoreArray _images;   /* Image: painted since the last present */

    struct Image {
        UIRect  area, clip;
        UIImage image;
    };

    static void iconRows(const UIMask &icon, int cellW, int cellH, uint8_t *rows);
    void presentImages(const PlatFramebuffer &fb, int cw, int ch, int originX, int originY,
                       CoreArray *dirty);

    UICellBuffer(const UICellBuffer &);
    UICellBuffer &operator=(const UICellBuffer &);
};

#endif /* UI_CELL_BUFFER_H */
