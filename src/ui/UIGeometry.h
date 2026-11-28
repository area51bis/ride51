/*
 * ui/UIGeometry.h - Points, sizes, rectangles and colours.
 *
 * Coordinates are in units of the active style (03 §2): cells in retro,
 * logical pixels in modern. Rectangles are half-open: x..x+w-1, y..y+h-1.
 */
#ifndef UI_GEOMETRY_H
#define UI_GEOMETRY_H

#include "core/defs.h"

typedef uint32_t UIColor;   /* 0x00RRGGBB, as the framebuffer */

/* Along a row (side by side) or a column (one above the other). */
enum UIOrientation {
    UI_HORIZONTAL,
    UI_VERTICAL
};

struct UIPoint {
    int x, y;
    UIPoint() : x(0), y(0) {}
    UIPoint(int _x, int _y) : x(_x), y(_y) {}
};

struct UISize {
    int w, h;
    UISize() : w(0), h(0) {}
    UISize(int _w, int _h) : w(_w), h(_h) {}
    /* The length along a row (w) or a column (h). */
    int along(UIOrientation o) const { return o == UI_HORIZONTAL ? w : h; }
};

/* Room inside the edges of a rectangle (margins). */
struct UIInsets {
    int left, top, right, bottom;
    UIInsets() : left(0), top(0), right(0), bottom(0) {}
    UIInsets(int l, int t, int r, int b) : left(l), top(t), right(r), bottom(b) {}
};

struct UIRect {
    int x, y, w, h;

    UIRect() : x(0), y(0), w(0), h(0) {}
    UIRect(int _x, int _y, int _w, int _h) : x(_x), y(_y), w(_w), h(_h) {}

    int  right() const { return x + w; }    /* first column outside */
    int  bottom() const { return y + h; }   /* first row outside */
    bool empty() const { return w <= 0 || h <= 0; }

    bool contains(int px, int py) const
    {
        return px >= x && py >= y && px < x + w && py < y + h;
    }

    bool intersects(const UIRect &o) const
    {
        return !empty() && !o.empty() && o.x < right() && x < o.right() && o.y < bottom() &&
               y < o.bottom();
    }

    UIRect intersection(const UIRect &o) const
    {
        int x0 = CORE_MAX(x, o.x), y0 = CORE_MAX(y, o.y);
        int x1 = CORE_MIN(right(), o.right()), y1 = CORE_MIN(bottom(), o.bottom());
        return (x1 > x0 && y1 > y0) ? UIRect(x0, y0, x1 - x0, y1 - y0) : UIRect();
    }

    /* Smallest rectangle containing both (an empty rectangle is ignored). */
    UIRect united(const UIRect &o) const
    {
        int x0, y0, x1, y1;
        if (empty()) {
            return o;
        }
        if (o.empty()) {
            return *this;
        }
        x0 = CORE_MIN(x, o.x);
        y0 = CORE_MIN(y, o.y);
        x1 = CORE_MAX(right(), o.right());
        y1 = CORE_MAX(bottom(), o.bottom());
        return UIRect(x0, y0, x1 - x0, y1 - y0);
    }

    UIRect translated(int dx, int dy) const { return UIRect(x + dx, y + dy, w, h); }
    UIRect inset(const UIInsets &in) const
    {
        return UIRect(x + in.left, y + in.top, CORE_MAX(w - in.left - in.right, 0),
                      CORE_MAX(h - in.top - in.bottom, 0));
    }

    bool operator==(const UIRect &o) const
    {
        return x == o.x && y == o.y && w == o.w && h == o.h;
    }
    bool operator!=(const UIRect &o) const { return !(*this == o); }
};

/* Converts lengths between the units of two styles (a retro cell is 8 x 16
 * logical pixels, a modern unit one): each axis scales by num / den,
 * rounded to the nearest unit. Rectangles convert their edges, so
 * rectangles that touched still touch. */
struct UIUnitConversion {
    int numX, denX, numY, denY;

    UIUnitConversion(int nx, int dx, int ny, int dy) : numX(nx), denX(dx), numY(ny), denY(dy) {}

    static int scale(int v, int num, int den)
    {
        return v >= 0 ? (v * num + den / 2) / den : -((-v * num + den / 2) / den);
    }
    int x(int v) const { return scale(v, numX, denX); }
    int y(int v) const { return scale(v, numY, denY); }

    UIRect rect(const UIRect &r) const
    {
        int x0 = x(r.x), y0 = y(r.y);
        return UIRect(x0, y0, x(r.right()) - x0, y(r.bottom()) - y0);
    }
    UISize size(const UISize &s) const { return UISize(x(s.w), y(s.h)); }
};

#endif /* UI_GEOMETRY_H */
