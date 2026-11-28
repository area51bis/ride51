#include "ui/UIDamage.h"

bool UIDamage::touches(const UIRect &a, const UIRect &b)
{
    /* Overlapping or sharing an edge: merging loses nothing. */
    return a.x <= b.right() && b.x <= a.right() && a.y <= b.bottom() && b.y <= a.bottom();
}

void UIDamage::add(const UIRect &r)
{
    UIRect merged = r;
    int i;

    if (r.empty()) {
        return;
    }
    /* Absorb every existing rectangle the new one touches; repeat, because
     * the grown rectangle may now touch others. */
    for (i = 0; i < _count; ) {
        if (touches(_rects[i], merged)) {
            merged = merged.united(_rects[i]);
            _rects[i] = _rects[--_count];
            i = 0;
        } else {
            i++;
        }
    }
    if (_count == MAX_RECTS) {
        merged = merged.united(bounds());
        _count = 0;
    }
    _rects[_count++] = merged;
}

UIRect UIDamage::bounds() const
{
    UIRect b;
    int i;
    for (i = 0; i < _count; i++) {
        b = b.united(_rects[i]);
    }
    return b;
}
