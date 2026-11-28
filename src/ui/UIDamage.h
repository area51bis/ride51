/*
 * ui/UIDamage.h - Accumulates the regions that need repainting (03 §5).
 *
 * Rectangles that overlap or touch are merged. Past MAX_RECTS the list
 * collapses into its bounding box: repainting slightly more is cheaper than
 * tracking hundreds of tiny regions.
 */
#ifndef UI_DAMAGE_H
#define UI_DAMAGE_H

#include "ui/UIGeometry.h"

class UIDamage {
public:
    enum { MAX_RECTS = 32 };

    UIDamage() : _count(0) {}

    void add(const UIRect &r);
    void clear() { _count = 0; }

    bool empty() const { return _count == 0; }
    int  count() const { return _count; }
    const UIRect &rect(int i) const { return _rects[i]; }

    /* Bounding box of all regions. */
    UIRect bounds() const;

private:
    UIRect _rects[MAX_RECTS];
    int    _count;

    static bool touches(const UIRect &a, const UIRect &b);
};

#endif /* UI_DAMAGE_H */
