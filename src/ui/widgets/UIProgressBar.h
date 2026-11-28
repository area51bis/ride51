/*
 * ui/widgets/UIProgressBar.h - Shows how far a task has gone (spec §4.3).
 * Optionally prints the percentage over the bar. It does not take the
 * focus and has no input.
 */
#ifndef UI_WIDGETS_PROGRESS_BAR_H
#define UI_WIDGETS_PROGRESS_BAR_H

#include "ui/UIWidget.h"

class UIProgressBar : public UIWidget {
public:
    UIProgressBar();

    /* Value in 0..maximum (clamped). */
    void setMaximum(int maximum);
    void setValue(int value);
    int  value() const { return _value; }
    int  maximum() const { return _max; }
    void setShowText(bool show);
    /* Done fraction in thousandths. */
    int  permille() const;

    virtual void   paint(UIPaintContext &ctx);
    /* Its text size's columns (default 10) wide. */
    virtual UISize preferredSize() const;
    virtual bool   expanding(UIOrientation o) const { return o == UI_HORIZONTAL; }

private:
    int  _value;
    int  _max;
    bool _showText;
};

#endif /* UI_WIDGETS_PROGRESS_BAR_H */
