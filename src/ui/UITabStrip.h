/*
 * ui/UITabStrip.h - Which tabs of a row fit, and which one is at a point
 * (shared by UITabControl and the dock groups, 03 §6, §8).
 *
 * Tabs are laid out left to right from the first one shown, each as wide
 * as the look says; the last unit of the room is kept for the mark of
 * hidden tabs. The first tab shown always shows, even cut. The strip
 * keeps the first tab shown and moves it so that the current tab shows,
 * using the room at the right to show earlier tabs again.
 *
 * Widths are given by the caller (an array with one width per tab, in
 * units). Positions are relative to the start of the room.
 */
#ifndef UI_TAB_STRIP_H
#define UI_TAB_STRIP_H

class UITabStrip {
public:
    UITabStrip() : _first(0) {}

    int  first() const { return _first; }
    void reset() { _first = 0; }

    /* Last tab shown when the strip starts at `first`. */
    static int lastShown(const int *widths, int count, int first, int room);
    int        lastShown(const int *widths, int count, int room) const
    {
        return lastShown(widths, count, _first, room);
    }
    /* Moves the first tab shown so that `current` shows. Returns whether
     * it changed. */
    bool keepShown(const int *widths, int count, int current, int room);
    /* Tab at `x` (from the start of the room), or -1. */
    int  tabAt(const int *widths, int count, int room, int x) const;
    /* The hidden tab whose mark is at `x` (from the start of the room): left
     * of it, the one before the first shown; right of the last shown, the
     * one after it; else -1. A click there shows that tab. */
    int  hiddenAt(const int *widths, int count, int room, int x) const;

private:
    int _first;
};

#endif /* UI_TAB_STRIP_H */
