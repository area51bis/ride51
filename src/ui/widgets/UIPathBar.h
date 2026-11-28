/*
 * ui/widgets/UIPathBar.h - A path whose parts can be chosen: "/home/user/
 * project" where a click on "user" goes to /home/user (file choosers).
 *
 * The parts are the root ("/", or "C:/" on Windows) and each component.
 * The part under the pointer shows highlighted; a click on it sends
 * UI_NOTIFY_ACTIVATED with chosen() set to its index (segmentPath gives its
 * path). From the keyboard (the bar takes the focus): Left/Right/Home/End
 * select a part, Enter or Space choose it. When the parts do not fit, the
 * leading ones are hidden behind a mark (the keys still reach them).
 *
 * setPath does not notify.
 */
#ifndef UI_WIDGETS_PATH_BAR_H
#define UI_WIDGETS_PATH_BAR_H

#include "ui/UILook.h"
#include "ui/UIStringList.h"

class UIPathBar : public UIWidget {
public:
    UIPathBar();
    virtual ~UIPathBar();

    /* An absolute, normalized path. */
    void            setPath(const char *path);
    const UIString &path() const { return _path; }

    int             segmentCount() const { return _segments.count(); }
    const UIString &segment(int i) const { return _segments.at(i); }
    /* The path up to and including part `i`. */
    void            segmentPath(int i, UIString *out) const;
    /* The part chosen last (UI_NOTIFY_ACTIVATED), or -1. */
    int             chosen() const { return _chosen; }
    /* The part at a local x, or -1. */
    int             segmentAt(int x) const;

    virtual void paint(UIPaintContext &ctx);
    /* A field's height, its text size's columns (default 40) wide. */
    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const { return o == UI_HORIZONTAL; }
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual void onFocusChanged(bool focused);

private:
    UIString     _path;
    UIStringList _segments;
    CoreArray    _ends;      /* size_t: byte length of the path up to each part */
    int          _hot;       /* part pointed at, or -1 */
    int          _cursor;    /* part selected with the keys */
    int          _pressed;   /* part held down, or -1 */
    int          _chosen;

    /* Layout of the parts that fit (the views' text points into the
     * segments); returns the index of the first part shown. The caller
     * frees *out with delete[]. */
    int  layoutSegments(UIPathSegmentView **out, int *count, bool *elided) const;
    void choose(int i);
};

#endif /* UI_WIDGETS_PATH_BAR_H */
