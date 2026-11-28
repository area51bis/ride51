#include "ui/UIPainter.h"

UIPainter::UIPainter(UIPainterKind kind) : _kind(kind), _depth(0)
{
    _frames[0].originX = 0;
    _frames[0].originY = 0;
}

UIPainter::~UIPainter()
{
}

void UIPainter::begin(const UIRect &surfaceClip)
{
    _depth = 0;
    _frames[0].originX = 0;
    _frames[0].originY = 0;
    _frames[0].clip = surfaceClip;
}

void UIPainter::pushFrame(const UIRect &area)
{
    const Frame &parent = _frames[_depth];
    Frame f;

    CORE_VERIFY(_depth + 1 < MAX_DEPTH);
    f.originX = parent.originX + area.x;
    f.originY = parent.originY + area.y;
    f.clip = parent.clip.intersection(UIRect(f.originX, f.originY, area.w, area.h));
    _frames[++_depth] = f;
}

void UIPainter::popFrame()
{
    CORE_VERIFY(_depth > 0);
    _depth--;
}

UIRect UIPainter::clip() const
{
    const Frame &f = _frames[_depth];
    return f.clip.translated(-f.originX, -f.originY);
}

UIRect UIPainter::toAbsoluteClipped(const UIRect &r) const
{
    const Frame &f = _frames[_depth];
    return r.translated(f.originX, f.originY).intersection(f.clip);
}
