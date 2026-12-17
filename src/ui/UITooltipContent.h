/*
 * ui/UITooltipContent.h - What a tooltip shows (D-047): plain text, or, for
 * code, a line of code colored by syntax (a declaration, the signature of
 * a call) with a range emphasized (the parameter being typed), the text
 * that documents it, an image under that text (a documentation comment's,
 * D-123), and a dimmed footer (where it is declared).
 *
 * Each part may be empty; a plain tooltip has only text. The roles give
 * the color of each byte of the code (none: the tooltip's color).
 *
 * Ownership: owns copies of everything. Thread-safety: none.
 */
#ifndef UI_TOOLTIP_CONTENT_H
#define UI_TOOLTIP_CONTENT_H

#include "core/array.h"
#include "ui/UIImage.h"
#include "ui/UIString.h"
#include "ui/UITheme.h"
#include "ui/UIWrappedText.h"

/* A tooltip's image: 0xAARRGGBB pixels, those of alpha under 128 not drawn (the tooltip's
 * background shows). */
class UITooltipImage {
public:
    UITooltipImage();
    UITooltipImage(const UITooltipImage &other);
    UITooltipImage &operator=(const UITooltipImage &other);
    ~UITooltipImage();

    /* `w` x `h` pixels, `stride` from one row to the next, copied. */
    void set(const uint32_t *pixels, int w, int h, int stride);
    void clear() { set(NULL, 0, 0, 0); }
    bool empty() const { return _w <= 0 || _h <= 0; }
    int  width() const { return _w; }
    int  height() const { return _h; }
    bool equals(const UITooltipImage &other) const;
    /* Its pixels over `bg`, to draw (UIPainter::drawImage; kept until it changes); `bg` also
     * the backdrop. */
    const UIImage &on(UIColor bg) const;
    /* Its size in units `unitW` x `unitH` pixels (a look's cells, or 1 x 1): the largest whole
     * scale within SIDE pixels a side, or scaled down to fit when it is larger. */
    UISize size(int unitW, int unitH) const;

    enum { SIDE = 128 };

private:
    CoreArray       _pixels;   /* uint32_t */
    int             _w, _h;
    mutable CoreArray _shown;   /* uint32_t: over _bg */
    mutable UIColor _bg;
    mutable bool    _ready;
    mutable UIImage _image;
};

/* The parts of a tooltip as a look paints them (UILook::paintTooltip). */
struct UITooltipView {
    const char   *code;
    size_t        codeLen;
    const UIRole *roles;     /* one per byte of `code`, or NULL */
    int           emBegin;   /* bytes [emBegin, emEnd) of `code`; -1: none */
    int           emEnd;
    const char   *text;
    size_t        textLen;
    const char   *footer;
    size_t        footerLen;
    const UITooltipImage *image;   /* under the text, or NULL */
};

class UITooltipContent {
public:
    UIString code;
    UIString text;
    UIString footer;
    int      emBegin;
    int      emEnd;
    UITooltipImage image;

    UITooltipContent();
    explicit UITooltipContent(const UIString &plain);
    UITooltipContent(const UITooltipContent &other);
    UITooltipContent &operator=(const UITooltipContent &other);
    ~UITooltipContent();

    void clear();
    bool empty() const
    {
        return code.empty() && text.empty() && footer.empty() && image.empty();
    }
    bool equals(const UITooltipContent &other) const;
    /* The color of each byte of the code (`count` roles; 0: none). */
    void setRoles(const UIRole *roles, size_t count);
    UITooltipView view() const;

private:
    CoreArray _roles;   /* UIRole */
};

/* The lines of each part of a tooltip, wrapped at `chars` characters
 * (the looks lay them out). */
struct UITooltipLines {
    UIWrappedText code;
    UIWrappedText text;
    UIWrappedText footer;

    UITooltipLines(const UITooltipView &view, int chars);
    /* Characters of the longest line of any part. */
    int widest() const;
};

#endif /* UI_TOOLTIP_CONTENT_H */
