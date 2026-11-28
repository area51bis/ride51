#include "ui/UITabStrip.h"

#include "core/defs.h"

int UITabStrip::lastShown(const int *widths, int count, int first, int room)
{
    int x = 0, i;
    /* The last unit is kept for the mark of hidden tabs. */
    for (i = first; i < count; i++) {
        x += widths[i];
        if (x > room - 1) {
            return CORE_MAX(i - 1, first);   /* the first one shows, even cut */
        }
    }
    return count - 1;
}

bool UITabStrip::keepShown(const int *widths, int count, int current, int room)
{
    int first = CORE_CLAMP(_first, 0, CORE_MAX(current, 0));
    while (first < current && current > lastShown(widths, count, first, room)) {
        first++;
    }
    /* Use the room at the right to show earlier tabs again. */
    while (first > 0 && lastShown(widths, count, first - 1, room) >=
                            CORE_MAX(current, lastShown(widths, count, first, room))) {
        first--;
    }
    if (first == _first) {
        return false;
    }
    _first = first;
    return true;
}

int UITabStrip::hiddenAt(const int *widths, int count, int room, int x) const
{
    int last = lastShown(widths, count, room), end = 0, i;
    for (i = _first; i <= last && i < count; i++) {
        end += widths[i];
    }
    if (_first > 0 && x < 0) {
        return _first - 1;
    }
    return last < count - 1 && x >= end ? last + 1 : -1;
}

int UITabStrip::tabAt(const int *widths, int count, int room, int x) const
{
    int last = lastShown(widths, count, room), tx = 0, i;
    for (i = _first; i <= last; i++) {
        if (x >= tx && x < tx + widths[i]) {
            return i;
        }
        tx += widths[i];
    }
    return -1;
}
