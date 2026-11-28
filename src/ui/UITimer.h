/*
 * ui/UITimer.h - A timer owned by a widget or another UI object (auto-repeat
 * of scroll bar arrows, tooltip delays).
 *
 * The timer runs on an app loop (usually UIScreen::loop()) and calls its
 * client's onTimer(). It is cancelled when stopped, restarted or destroyed,
 * so a widget that owns a UITimer as a member can never be called back
 * after it is gone. Without a loop (a screen that has none) start() does
 * nothing and the timer stays inactive.
 *
 * fire() runs the client at once as if the timer had expired, so tests can
 * drive timed behaviour without waiting.
 *
 * Ownership: the timer does not own its client or the loop.
 * Thread-safety: UI thread only.
 */
#ifndef UI_TIMER_H
#define UI_TIMER_H

#include "app/loop.h"

class UITimer;

class UITimerClient {
public:
    virtual ~UITimerClient();
    virtual void onTimer(UITimer &timer) = 0;
};

class UITimer {
public:
    /* Delays shared by everything that repeats while a button is held. */
    enum {
        REPEAT_DELAY_MS = 400,     /* from the press to the first repeat */
        REPEAT_INTERVAL_MS = 50    /* between repeats */
    };

    explicit UITimer(UITimerClient *client);
    ~UITimer();

    /* (Re)starts: onTimer after `ms`, then every `ms` if `repeat`. */
    void start(AppLoop *loop, unsigned ms, bool repeat);
    void stop();
    bool active() const { return _id != 0; }

    /* Runs onTimer now, as if the timer expired (a one-shot timer stops
     * first, as it would). Does nothing when the timer is not active. */
    void fire();

private:
    UITimerClient *_client;
    AppLoop       *_loop;
    AppTimerId     _id;
    bool           _repeat;

    static void expired(void *user);

    UITimer(const UITimer &);
    UITimer &operator=(const UITimer &);
};

#endif /* UI_TIMER_H */
