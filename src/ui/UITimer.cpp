#include "ui/UITimer.h"

UITimerClient::~UITimerClient()
{
}

UITimer::UITimer(UITimerClient *client) : _client(client), _loop(NULL), _id(0), _repeat(false)
{
}

UITimer::~UITimer()
{
    stop();
}

void UITimer::start(AppLoop *loop, unsigned ms, bool repeat)
{
    stop();
    if (!loop) {
        return;
    }
    _loop = loop;
    _repeat = repeat;
    _id = app_loop_add_timer(loop, (uint64_t)ms * 1000000u, repeat, expired, this);
}

void UITimer::stop()
{
    if (_id) {
        app_loop_cancel_timer(_loop, _id);
        _id = 0;
    }
}

void UITimer::expired(void *user)
{
    UITimer *t = static_cast<UITimer *>(user);
    if (!t->_repeat) {
        t->_id = 0;   /* the loop already dropped a one-shot timer */
    }
    t->_client->onTimer(*t);
}

void UITimer::fire()
{
    if (!_id) {
        return;
    }
    if (!_repeat) {
        stop();
    }
    _client->onTimer(*this);
}
