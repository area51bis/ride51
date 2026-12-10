/*
 * ui/retro/UICellPainter.h - Painter for the retro style: writes character cells
 * into a UICellBuffer (03 §5-6).
 */
#ifndef UI_CELL_PAINTER_H
#define UI_CELL_PAINTER_H

#include "ui/retro/UICellBuffer.h"
#include "ui/UIPainter.h"

class UICellPainter : public UIPainter {
public:
    explicit UICellPainter(UICellBuffer *target);

    virtual void fillRect(const UIRect &r, UIColor color);
    virtual int  drawText(int x, int y, const char *utf8, size_t len, UIColor fg, UIColor bg);
    /* Marks the cells (UICellBuffer::IMAGE_CHAR) and leaves the image to
     * the buffer, which draws it when presented. */
    virtual void drawImage(const UIRect &area, const UIImage &image);

    /* Writes one character cell (clipped). */
    void put(int x, int y, uint32_t ch, UIColor fg, UIColor bg);
    /* Writes a character over what is already painted, keeping that cell's
     * background (e.g. a button shadow or a label on a dialog). */
    void putOver(int x, int y, uint32_t ch, UIColor fg);
    /* The same with an icon in place of the character (a cell's: the look's, D-107). */
    void putIcon(int x, int y, const UIMask &icon, UIColor fg, UIColor bg);
    void putIconOver(int x, int y, const UIMask &icon, UIColor fg);
    /* Swaps the colors of an already painted cell (block text cursor). */
    void invert(int x, int y);

    /* Fills a rectangle with one character (e.g. a desktop pattern). */
    void fillChar(const UIRect &r, uint32_t ch, UIColor fg, UIColor bg);

    /* Classic shadow: the cells already painted under `r` keep their
     * characters but take the shadow colors. */
    void shade(const UIRect &r, UIColor fg, UIColor bg);

private:
    UICellBuffer *_target;

    /* The cell at a local position, or NULL when clipped. */
    UICell *cell(int x, int y);
};

#endif /* UI_CELL_PAINTER_H */
