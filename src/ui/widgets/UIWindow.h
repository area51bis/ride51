/*
 * ui/widgets/UIWindow.h - Overlapping window with a frame (03 §6, spec §4.1).
 *
 * The widget rectangle includes the look's shadow margin; frameRect() is
 * the window proper. The window is a focus scope and raises itself when
 * clicked. It is active while it holds the keyboard focus (focus within).
 *
 * Mouse: drag the title to move, the side and bottom edges or the bottom
 * corners to resize (the cursor shows which), click [■] to close and [↑]
 * to zoom (maximize/restore); double-click the title also zooms. Esc while
 * moving or resizing puts the window back. Keyboard actions (close, zoom,
 * next window…) are commands defined by the application, which call
 * close() / zoom() (11 §4).
 *
 * Content: one child (setContent) laid out in the client area. Closing
 * asks canClose(); by default the window is then destroyed.
 *
 * Controls: keys the focused control leaves unhandled reach the window.
 * Alt+letter activates the control with that hotkey (before the menu bar
 * sees it); a plain letter does the same, since the focused control did
 * not take it as text; Enter activates the default button.
 */
#ifndef UI_WIDGETS_WINDOW_H
#define UI_WIDGETS_WINDOW_H

#include "ui/UIFrameDrag.h"
#include "ui/UILook.h"
#include "ui/UIString.h"

class UIWindow : public UIWidget {
public:
    explicit UIWindow(const char *title);

    void setTitle(const char *title);
    const UIString &title() const { return _title; }
    void setNumber(int number);
    void setKind(UIFrameKind kind);
    void setClosable(bool closable) { _closable = closable; invalidate(); }
    void setZoomable(bool zoomable) { _zoomable = zoomable; invalidate(); }
    void setResizable(bool resizable) { _resizable = resizable; invalidate(); }
    bool resizable() const { return _resizable; }
    /* The smallest frame resizing leaves (never below the look's minimum;
     * default: the look's). */
    void setMinimumSize(const UISize &size) { _minSize = size; }

    /* Sets the content widget (owned), laid out in the client area. */
    void      setContent(UIWidget *content);
    UIWidget *content() const { return _content; }

    /* The window proper (without shadow), in parent coordinates. */
    UIRect frameRect() const;
    void   setFrameRect(const UIRect &frame);

    bool active() const { return _active; }

    /* Closes the window (if closable and canClose agrees). Dialogs end instead. */
    virtual void close();
    void zoom();
    bool zoomed() const { return _zoomed; }
    /* After the parent was resized: a zoomed window fills it again, others
     * move so that their title bar stays reachable. A parent of no size
     * (a dock layout being rebuilt) changes nothing. */
    void fitToParent();

    virtual void paint(UIPaintContext &ctx);
    virtual void layout();
    /* Converts the frame (not the shadow, which each look sizes) and the
     * frame to restore. */
    virtual void convertUnits(const UIStyleChange &change);
    virtual bool containsPoint(int x, int y) const;
    virtual PlatCursor cursorAt(int x, int y) const;
    virtual bool onMouse(const UIMouseEvent &e);
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);
    virtual void onFocusChanged(bool focused);
    virtual void onFocusWithinChanged(bool inside);

protected:
    /* Return false to refuse closing (e.g. unsaved changes). */
    virtual bool canClose();

private:
    enum Drag { DRAG_NONE, DRAG_FRAME, DRAG_BUTTON };

    UIString    _title;
    int         _number;
    UIFrameKind _kind;
    bool        _closable, _zoomable, _resizable;
    bool        _active;
    bool        _zoomed;
    UIRect      _restoreFrame;      /* frame before zooming */
    UISize      _minSize;           /* setMinimumSize's, or none */
    UIWidget   *_content;
    Drag        _drag;
    UIFrameDrag _frameDrag;        /* moving or resizing */
    UIFramePart _pressed;            /* frame button held down */
    bool        _pressedInside;

    UIFrameInfo frameInfo() const;
    UISize      shadow() const;
    UIRect      localFrame() const;
    /* How much of the title must stay inside the parent: four characters
     * and its line. */
    UISize      titleKeep() const;
    /* Keeps a frame position where the title bar can still be grabbed. */
    UIRect      clampToParent(const UIRect &frame) const;
    void        endDrag(bool cancelled);
};

#endif /* UI_WIDGETS_WINDOW_H */
