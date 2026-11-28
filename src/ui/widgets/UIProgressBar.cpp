#include "ui/widgets/UIProgressBar.h"

#include "ui/UILook.h"

UIProgressBar::UIProgressBar() : _value(0), _max(100), _showText(true)
{
}

void UIProgressBar::setMaximum(int maximum)
{
    _max = CORE_MAX(maximum, 1);
    _value = CORE_MIN(_value, _max);
    invalidate();
}

void UIProgressBar::setValue(int value)
{
    value = CORE_CLAMP(value, 0, _max);
    if (value != _value) {
        _value = value;
        invalidate();
    }
}

void UIProgressBar::setShowText(bool show)
{
    _showText = show;
    invalidate();
}

int UIProgressBar::permille() const
{
    return (int)((int64_t)_value * 1000 / _max);
}

void UIProgressBar::paint(UIPaintContext &ctx)
{
    UIProgressView v;
    v.permille = permille();
    v.showText = _showText;
    v.enabled = effectivelyEnabled();
    ctx.look->paintProgressBar(ctx, localRect(), v);
}

UISize UIProgressBar::preferredSize() const
{
    const UILook *l = look();
    return l ? UISize(textSize(UISize(10, 1)).w * l->charWidth(), l->progressBarHeight()) : size();
}
