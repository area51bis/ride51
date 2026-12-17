/*
 * ui/widgets/UIPictureView.h - A picture that takes the keyboard and the
 * mouse: an emulator's screen (D-051), in its own window or in an IDE
 * panel.
 *
 * It shows a UIImage scaled to fit with its shape, black around it
 * (UIPainter::drawImage); in a window the GPU draws, the GPU scales it
 * (UIScreen::gpu), and new pixels of the same size are given to it
 * without painting anything. While it has the focus every key goes to its
 * listener, presses and releases, by position (scancode; a held key's
 * auto-repeat apart, pictureKeyRepeat), except the
 * pass keys (Right Ctrl alone by default; the application adds its own,
 * such as the one that captures the input), which go on to the
 * application's shortcuts: that is how the user gets the keyboard back (a
 * menu, the documents, the end of a capture). Typed text is swallowed.
 * Keys still held when the focus leaves are released, and so are the
 * buttons. The mouse's movement is told in physical pixels together with
 * the size of the picture as shown, so the listener can turn it into its
 * own units, also while the application has captured the input for the
 * view (UIApplication::captureInput: the pointer does not move then, only
 * its movement counts); a press focuses the view.
 *
 * Ownership: does not own the listener or the pixels.
 * Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_PICTURE_VIEW_H
#define UI_WIDGETS_PICTURE_VIEW_H

#include "ui/UIImage.h"
#include "ui/UIWidget.h"

class UIPictureListener {
public:
    virtual ~UIPictureListener();
    /* A key went down or up: once each, however long it is held. */
    virtual void pictureKey(PlatScancode scancode, bool down) = 0;
    /* A held key repeats (the host's auto-repeat); by default nothing (a
     * keyboard that repeats by itself, such as the PC's, uses it). */
    virtual void pictureKeyRepeat(PlatScancode scancode);
    /* The pointer moved (dx, dy) pixels over the picture, which shows
     * width x height pixels. */
    virtual void pictureMotion(int dx, int dy, int width, int height) = 0;
    /* The buttons held: bit 0 left, 1 right, 2 middle. */
    virtual void pictureButtons(unsigned buttons) = 0;
    /* The pointer is over the image's pixel (x, y), or off the image (-1, -1); by default
     * nothing (a light gun aims with it). */
    virtual void picturePoint(int x, int y);
};

class UIPictureView : public UIWidget {
public:
    UIPictureView();

    void setListener(UIPictureListener *listener) { _listener = listener; }
    /* The picture; set it again whenever its pixels changed (it is drawn
     * again). */
    void           setImage(const UIImage &image);
    const UIImage &image() const { return _image; }
    /* A key that is not the picture's: with exactly these modifiers
     * (PlatModifier bits of Ctrl, Alt, Shift, Super). */
    void addPassKey(PlatScancode scancode, uint32_t modifiers);
    void clearPassKeys() { _passCount = 0; }
    /* No host pointer over the picture (the emulated one shows). */
    void setPointerHidden(bool hidden) { _pointerHidden = hidden; }
    /* The size in units it needs to show the picture at its own width (one pixel of it a
     * pixel of the screen, its shape kept); 0 x 0 without one. */
    UISize naturalSize() const;
    /* Keys held now (tests). */
    int  heldKeys() const;

    virtual void paint(UIPaintContext &ctx);
    /* It fills the room it is given (the picture scaled into it). */
    virtual bool expanding(UIOrientation o) const
    {
        CORE_UNUSED(o);
        return true;
    }
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onKeyUp(const UIKeyEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);
    virtual bool onMouse(const UIMouseEvent &e);
    virtual void onFocusChanged(bool focused);
    virtual PlatCursor cursorAt(int x, int y) const;

private:
    UIPictureListener *_listener;
    UIImage            _image;
    enum { MAX_PASS = 4 };
    struct PassKey {
        PlatScancode scancode;
        uint32_t     modifiers;
    };
    PassKey            _pass[MAX_PASS];
    int                _passCount;
    bool               _pointerHidden;
    bool               _gpuPainted;   /* painted for the window's GPU (UIScreen::gpu) */
    unsigned           _buttons;
    uint8_t            _held[(PLAT_SCANCODE_COUNT + 7) / 8];

    void pointAt(int px, int py, int *x, int *y) const;

    bool held(PlatScancode sc) const { return (_held[sc / 8] >> (sc % 8)) & 1; }
    void setHeld(PlatScancode sc, bool on);
    void releaseAll();
    bool passes(const UIKeyEvent &e) const;
};

#endif /* UI_WIDGETS_PICTURE_VIEW_H */
