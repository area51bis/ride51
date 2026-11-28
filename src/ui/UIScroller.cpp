#include "ui/UIScroller.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"

UIScrollerClient::~UIScrollerClient()
{
}

UIScroller::UIScroller(UIWidget *owner, UIScrollerClient *client)
    : _owner(owner), _client(client), _max(0), _pos(0), _target(0), _timer(this)
{
}

void UIScroller::show(int position)
{
    if (position != _pos) {
        _pos = position;
        _client->scrollerMoved(*this);
    }
}

void UIScroller::setMaximum(int maximum)
{
    _max = CORE_MAX(maximum, 0);
    _target = CORE_CLAMP(_target, 0, _max);
    if (_pos > _max) {
        jumpTo(_target);
    }
}

void UIScroller::jumpTo(int position)
{
    _timer.stop();
    _target = CORE_CLAMP(position, 0, _max);
    show(_target);
}

void UIScroller::glideTo(int position)
{
    const UILook *l = _owner->look();
    UIScreen *s = _owner->screen();
    position = CORE_CLAMP(position, 0, _max);
    if (!l || !l->smoothScrolling() || !s || !s->loop()) {
        jumpTo(position);
        return;
    }
    _target = position;
    if (_target != _pos && !_timer.active()) {
        _timer.start(s->loop(), FRAME_MS, true);
    }
}

/* Eases out: each frame covers a third of what is left (at least a unit),
 * so a wheel notch takes about ten frames and long moves start fast. */
void UIScroller::onTimer(UITimer &timer)
{
    int left = _target - _pos, step = left / 3;
    CORE_UNUSED(timer);
    if (step == 0) {
        step = left > 0 ? 1 : -1;
    }
    show(left == 0 ? _pos : _pos + step);
    if (_pos == _target) {
        _timer.stop();
    }
}
