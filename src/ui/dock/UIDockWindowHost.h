/*
 * ui/dock/UIDockWindowHost.h - What the dock area needs to put a panel in
 * a window of the system (the "Window" view mode, IntelliJ's; 03 §6,
 * D-051).
 *
 * The application (UIApplication) implements it: each such window has a
 * screen of its own whose root the panel's group fills, and shares the
 * application's look, theme, commands, clipboard and loop. The dock area
 * keeps deciding everything else (modes, layouts, commands).
 *
 * Closing: closeWindow gives the group back at once, but the window and
 * its screen go only after the current event, because the event that
 * closes it (a click in its panel menu) may still be on that screen's
 * stack.
 *
 * Thread-safety: UI thread only.
 */
#ifndef UI_DOCK_DOCK_WINDOW_HOST_H
#define UI_DOCK_DOCK_WINDOW_HOST_H

#include "ui/UIGeometry.h"

class UIDockGroup;
class UIScreen;

class UIDockWindowHost {
public:
    virtual ~UIDockWindowHost();

    /* Opens a window titled `title` whose client is `size` units of the
     * current style, with `group` (taken) filling it. Returns false when
     * it cannot (the group stays the caller's). */
    virtual bool openWindow(UIDockGroup *group, const char *title, UISize size) = 0;
    /* Takes `group` out of its window (it comes back detached) and closes
     * the window after the current event. */
    virtual void closeWindow(UIDockGroup *group) = 0;
    /* The client size of the window of `group`, in units. */
    virtual UISize windowSize(const UIDockGroup *group) = 0;
    /* The screen whose window has the keyboard focus of the system: the
     * dock commands act on its panel. */
    virtual UIScreen *activeScreen() = 0;
    /* Brings the window of `screen` (the main one, or a panel's) to the
     * front with the focus, and makes it the active screen. */
    virtual void activateScreen(UIScreen *screen) = 0;
};

#endif /* UI_DOCK_DOCK_WINDOW_HOST_H */
