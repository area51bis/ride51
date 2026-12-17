/*
 * ui/widgets/UISlider.h - A value chosen along a track (spec §4.3; Qt's QSlider, Windows'
 * trackbar): a whole number from a minimum to a maximum, horizontal.
 *
 * Keyboard: Left and Down a step back, Right and Up one forward, Page Down and Page Up a page
 * (a tenth of the range, at least a step), Home and End the ends. Mouse: a press on the
 * thumb drags it; elsewhere on the track the thumb goes there and drags from there (GTK's);
 * the wheel steps. Changes made by the user send UI_NOTIFY_CHANGED; setValue does not.
 */
#ifndef UI_WIDGETS_SLIDER_H
#define UI_WIDGETS_SLIDER_H

#include "ui/UILook.h"

class UISlider : public UIWidget {
public:
    UISlider();

    void setRange(int minimum, int maximum);
    void setValue(int value);
    int  value() const { return _value; }
    int  minimum() const { return _min; }
    int  maximum() const { return _max; }

    /* The value whose thumb is at `x` (local). */
    int valueAt(int x) const;

    virtual void   paint(UIPaintContext &ctx);
    /* Its text size's columns (default 16) wide. */
    virtual UISize preferredSize() const;
    virtual bool   expanding(UIOrientation o) const { return o == UI_HORIZONTAL; }
    virtual bool   onKey(const UIKeyEvent &e);
    virtual bool   onMouse(const UIMouseEvent &e);

private:
    int  _min, _max, _value;
    bool _dragging;
    int  _grab;   /* the pointer's distance from the thumb's middle while dragging */

    int  thumbMiddle() const;
    void userSet(int value);
};

#endif /* UI_WIDGETS_SLIDER_H */
