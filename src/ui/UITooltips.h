/*
 * ui/UITooltips.h - Shows the tooltip of what lies under a resting pointer
 * (spec §4.3 Tooltip).
 *
 * The screen feeds every pointer movement. When the pointer rests for
 * DELAY_MS, the widget under it (then its ancestors) is asked for a text
 * with UIWidget::tooltipAt; the tooltip appears below the pointer (above
 * it near the bottom), above every other widget, and does not take the
 * mouse or the focus. It hides when the pointer leaves the part it
 * belongs to, on any key, button or wheel, while the mouse is captured
 * (a drag), and when that widget goes away. Moving within the part keeps
 * it; moving on to another part shows the next one after a new rest.
 *
 * A widget may give a tooltip the pointer can go into instead
 * (UIWidget::tooltipPopupAt: a value to inspect): shown in a UITooltipFrame
 * right below its part, touching it; it stays while the pointer is on the
 * part or inside it, and takes the mouse there (a click opens a node of
 * its tree); a key, or a button or the wheel outside it, hides it.
 *
 * Without an app loop (no timers) tooltips never show.
 *
 * Ownership: the screen owns this object; the tooltip widget is a child of
 * the screen's root while shown.
 * Thread-safety: UI thread only.
 */
#ifndef UI_TOOLTIPS_H
#define UI_TOOLTIPS_H

#include "ui/UITimer.h"
#include "ui/UITooltipContent.h"
#include "ui/UIWidget.h"

class UIScreen;

/* A tooltip box (UILook::paintTooltip) with its shadow, above everything,
 * that the mouse goes through: what UITooltips shows, and hints a widget
 * keeps up while the user types (parameter info, UICodeEditor). */
class UITooltipWidget : public UIWidget {
public:
    explicit UITooltipWidget(const UITooltipContent &content);

    const UITooltipContent &content() const { return _content; }
    void                    setContent(const UITooltipContent &content);
    /* Its box (local); the widget is larger by the look's shadow. */
    UIRect                  box() const;
    /* Places it so its box is at `box`'s position (parent units), sized
     * for its content. */
    void                    placeBox(int x, int y);
    /* The size of the box for its content. */
    UISize                  boxSize() const;

    virtual bool containsPoint(int x, int y) const;
    virtual void paint(UIPaintContext &ctx);

private:
    UITooltipContent _content;
};

/* A tooltip's box holding a widget the mouse reaches (an inspector of a value) above a
 * tooltip's content (the documentation): what tooltipPopupAt gives is shown in one. */
class UITooltipFrame : public UIWidget {
public:
    /* `inspector` (owned) above `content` (may be empty). */
    UITooltipFrame(UIWidget *inspector, const UITooltipContent &content);

    UIWidget               *inspector() const { return _inspector; }
    const UITooltipContent &content() const { return _content; }
    /* Its box (local); the widget is larger by the look's shadow. */
    UIRect                  box() const;
    /* The size of the box: the inspector's preferred size and the content's. */
    UISize                  boxSize() const;
    void                    placeBox(int x, int y);

    virtual void layout();
    virtual void paint(UIPaintContext &ctx);
    /* The inspector's rows changed (a node opened): the box fits them again. */
    virtual bool onNotify(const UINotification &n);

private:
    UIWidget        *_inspector;
    UITooltipContent _content;

    /* Room around the inspector: an empty tooltip's. */
    UISize padding() const;
};

class UITooltips : private UITimerClient {
public:
    enum { DELAY_MS = 600 };

    explicit UITooltips(UIScreen *screen);
    virtual ~UITooltips();

    /* The pointer is at screen units (x, y) over `w` (NULL: off the
     * screen or captured by a drag). */
    void pointerMoved(UIWidget *w, int x, int y);
    /* A key, button or wheel: hide, and wait for the pointer to move. */
    void hide();
    /* The widget whose tooltip the key being handled hid (UIScreen hides it first), NULL
     * none: a command of that key acts on what the tooltip showed (F1: its help). Valid until
     * the key is handled (keyHandled). */
    UIWidget *hiddenByKey() const { return _hidden; }
    void      keyHandled() { _hidden = NULL; }
    /* `w` (and its subtree) is going away. */
    void forget(UIWidget *w);
    /* Shows `content` now for `source`, below (or above) the screen point
     * `at`, as if the pointer rested on `area` (screen units): a tooltip
     * asked for from the keyboard (the documentation at the cursor). */
    void showContent(UIWidget *source, const UIRect &area, UIPoint at,
                     const UITooltipContent &content);

    bool                    shown() const { return _tip != NULL || _frame != NULL; }
    /* The tooltip the pointer can go into, while shown; NULL otherwise. */
    UITooltipFrame         *popup() const { return _frame; }
    /* Whether `w` lies in that tooltip (a button there does not hide it). */
    bool                    holds(const UIWidget *w) const;
    const UITooltipContent &content() const { return _content; }
    /* Its plain text (the documentation of code). */
    const UIString         &text() const { return _content.text; }
    /* Where the tooltip's box is shown (screen units); empty when hidden. */
    UIRect                  bounds() const;
    /* The rest timer (tests fire it). */
    UITimer        &timer() { return _timer; }

private:
    UIScreen        *_screen;
    UITimer          _timer;
    UITooltipWidget *_tip;       /* shown tooltip (owned by the root), or NULL */
    UITooltipFrame  *_frame;     /* or the one the pointer can go into */
    UIWidget        *_source;    /* widget whose tip is shown */
    UIWidget        *_hidden;    /* whose tip the last hide() hid (hiddenByKey) */
    UIRect           _area;      /* its part, in screen units */
    UITooltipContent _content;
    UIWidget        *_under;     /* widget under the resting pointer */
    UIPoint          _pointer;   /* screen units */

    virtual void onTimer(UITimer &timer);
    void         show();
    void         present(UIWidget *source, const UIRect &area, UIPoint at,
                         const UITooltipContent &content);
    void         presentFrame(UIWidget *source, const UIRect &area, UIWidget *inspector,
                              const UITooltipContent &below);
};

#endif /* UI_TOOLTIPS_H */
