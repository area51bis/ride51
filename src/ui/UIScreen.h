/*
 * ui/UIScreen.h - Hosts a widget tree on a surface (03 §5, §8).
 *
 * Responsibilities, identical in both styles:
 *   - translating platform events (pixels) into widget events (units);
 *   - keyboard focus, Tab navigation within focus scopes, focus-within
 *     notifications (active windows);
 *   - command shortcuts for keys nobody handled, and the commands that act
 *     on the focus (UIFocusCommands);
 *   - context menus: a right-button press nobody handled, Shift+F10 and
 *     the Menu key ask the widget, then its ancestors (onContextMenu);
 *   - tooltips of the widget under a resting pointer (UITooltips);
 *   - mouse capture between press and release, and hover tracking;
 *   - modal widgets (menus, dialogs): input outside them is redirected;
 *   - modal runs: a nested app loop that lasts until a dialog ends;
 *   - deferred destruction (a window may close itself from its own handler);
 *   - accumulating damage and repainting it bottom to top.
 *
 * Ownership: owns the root widget (and so the whole tree) and widgets
 * queued with destroyLater. Does not own the surface, look, commands, the
 * app loop or a clipboard given with setClipboard.
 * Thread-safety: UI thread only.
 */
#ifndef UI_SCREEN_H
#define UI_SCREEN_H

#include "app/loop.h"
#include "core/array.h"
#include "ui/UIDamage.h"
#include "ui/UIClipboard.h"
#include "ui/UICommandTable.h"
#include "ui/UIFocusCommands.h"
#include "ui/UILook.h"
#include "ui/UIString.h"
#include "ui/UISurface.h"
#include "ui/UITooltips.h"
#include "ui/UIWidget.h"

class UIScreen {
public:
    UIScreen(UISurface *surface, UILook *look, const UITheme &theme);
    ~UIScreen();

    /* The root covers the whole surface. Takes ownership; deletes the old one. */
    void      setRoot(UIWidget *root);
    UIWidget *root() const { return _root; }

    const UITheme &theme() const { return _theme; }
    /* The look takes the theme's options and everything is laid out
     * again. */
    void setTheme(const UITheme &theme);
    const UILook *look() const { return _look; }
    UISurface    *surface() const { return _surface; }

    /* Switches to another style: its surface (already sized to the window)
     * and look, which takes the current theme. The geometry of every
     * widget is converted to the new units (UIWidget::convertUnits) and
     * laid out again. The caller keeps owning the old surface and look,
     * and must not delete them before this returns. Not during a modal
     * run. */
    void setStyle(UISurface *surface, UILook *look);

    /* Shortcuts of unhandled keys are looked up here (may be NULL). The
     * standard edit commands (UI_COMMAND_CUT…) are added to the table if
     * it lacks them, and routed to this screen's focus. */
    void setCommands(UICommandTable *commands);
    UICommandTable *commands() const { return _commands; }
    /* Handler of the commands that act on the focused widget. */
    UIFocusCommands &focusCommands() { return _focusCommands; }
    UITooltips      &tooltips() { return _tooltips; }

    /* The application's loop, which modal runs nest into (may be NULL until
     * a modal run is needed). */
    void     setLoop(AppLoop *loop) { _loop = loop; }
    AppLoop *loop() const { return _loop; }

    /* Clipboard for text widgets. NULL restores the in-process one. */
    void         setClipboard(UIClipboard *clipboard);
    UIClipboard *clipboard() const { return _clipboard; }

    /* The folder the file choosers start in, the last one they chose in
     * (UIFileDialog); empty: the directory the program started from. The
     * application shares one among its screens (NULL restores the
     * screen's own). */
    void      setChooserFolder(UIString *folder) { _chooserFolder = folder ? folder : &_ownFolder; }
    UIString &chooserFolder() const { return *_chooserFolder; }

    /* ---- Platform side ------------------------------------------------- */

    void resize(int widthPx, int heightPx);

    /* Dispatches one platform event. Returns false for events the screen does
     * not consume (close requests, wake-ups), which the application handles.
     * Widgets see the modifier keys held, never Caps Lock's or Num Lock's state. */
    bool handleEvent(const PlatEvent &ev);

    void paint();
    void render(PlatWindow *window);   /* paint + present, if anything changed */
    /* Something to paint, or a picture for the GPU to show (updatePicture). */
    bool needsPaint() const { return !_damage.empty() || _surface->picturePending(); }

    /* The window is drawn by the GPU (D-135): its pictures are (UIImage::gpu). */
    void setGpu(bool gpu) { _gpu = gpu; }
    bool gpu() const { return _gpu; }
    /* New pixels of the GPU's picture where it already is (nothing painted). */
    void updatePicture(const UIImage &image) { _surface->setPicture(image); }

    /* ---- Widget side --------------------------------------------------- */

    UIWidget *focus() const { return _focus; }
    /* The widget that commands acting on the focus address: the focus, or
     * while menus are open (modal widgets pushed without taking the
     * focus), the widget that had it before and gets it back. */
    UIWidget *commandFocus() const;
    UIWidget *hovered() const { return _hover; }
    UIWidget *captured() const { return _capture; }

    /* The input captured by `w` (an emulator's screen; NULL ends it): every
     * mouse event goes to it wherever the pointer is, and it keeps the
     * focus. Ends by itself if `w` goes. The application captures the
     * system's input with it (UIApplication::captureInput). */
    void      setInputGrab(UIWidget *w);
    UIWidget *inputGrab() const { return _grab; }

    bool setFocus(UIWidget *w);
    void focusNext(bool forward);
    /* Focuses the first focusable widget inside `scope` (not `scope` itself).
     * Returns false if there is none. */
    bool focusFirstIn(UIWidget *scope);

    /* Modal widgets: while one is active, input outside it goes to it (so a
     * menu can close on an outside click) and the focus cannot move outside
     * it. The focus held before pushModal is given back by popModal (unless
     * that widget was removed meanwhile). With `takeFocus` the focus moves
     * straight into `w` (a dialog: the window that had it turns inactive);
     * otherwise it stays where it is and keys go to `w` while the focus is
     * outside it (a menu: the field below keeps its selection and cursor). */
    void      pushModal(UIWidget *w, bool takeFocus = false);
    void      popModal(UIWidget *w);
    UIWidget *modal() const { return _modalCount ? _modal[_modalCount - 1] : NULL; }

    /* Makes `w` modal, gives it the focus and runs a nested app loop until
     * `*done` (dialogs) or the application quits; then pops it, which gives
     * the focus back. Returns false when the application is quitting.
     * Widgets destroyed meanwhile are deleted only after the outermost modal
     * run returns, because the handlers that started the runs are still on
     * the stack. The root cannot be replaced during a modal run. */
    bool runModal(UIWidget *w, const bool *done);
    bool inModalRun() const { return _modalRuns > 0; }

    /* Detaches `w` now and deletes it once the current event is done. */
    void destroyLater(UIWidget *w);

    void damage(const UIRect &screenRect) { _damage.add(screenRect); }
    void damageAll();

    /* `w` (and its subtree) is being removed, hidden or disabled. */
    void forgetSubtree(UIWidget *w);

    /* Whether `w` (a window, a dock panel) lost the activation: the focus
     * is on another widget, outside every transient overlay. The focus
     * going into a menu or a drop-down list, or nowhere, keeps `w` active. */
    bool activationLeft(const UIWidget *w) const;

    /* The mouse cursor the widget under the pointer (or holding the mouse)
     * asks for (UIWidget::cursorAt); the application shows it. Asked again
     * when the pointer moves and when a modifier key is pressed or
     * released (Ctrl over a name: a hand). */
    PlatCursor cursor() const { return _cursor; }
    /* The modifier keys held now (PlatModifier bits), as the last event
     * left them: a modifier's own press or release counts. */
    uint32_t   modifiers() const { return _modifiers; }

    /* Deepest visible widget at a screen position, or NULL. */
    UIWidget *widgetAt(int x, int y) const;

    /* Widgets that show the state of commands (toolbars, status bars)
     * register here (idempotent): before each frame the screen calls their
     * refreshCommandState(), so a command enabled or disabled meanwhile
     * repaints them. A widget leaves the list when it is removed, hidden
     * or destroyed, and registers again when it next paints. */
    void watchCommands(UIWidget *w);
    void refreshCommandViews();

    /* Asks `w`, then its ancestors (not beyond a modal widget), to open a
     * context menu: at the screen position (x, y) for the mouse, at each
     * widget's contextMenuPoint() with `keyboard`. */
    bool openContextMenu(UIWidget *w, int x, int y, bool keyboard);

private:
    enum { MAX_MODAL = 8 };

    UISurface      *_surface;
    UILook         *_look;
    UITheme         _theme;
    UICommandTable *_commands;
    AppLoop        *_loop;
    int             _modalRuns;   /* nested runModal depth */
    UIMemoryClipboard _memoryClipboard;
    UIClipboard    *_clipboard;
    UIString        _ownFolder;
    UIString       *_chooserFolder;
    bool            _gpu;
    UIWidget       *_root;
    UIWidget       *_focus;
    UIWidget       *_hover;
    UIWidget       *_capture;
    UIWidget       *_grab;
    PlatCursor      _cursor;
    uint32_t        _modifiers;
    int             _pointerX, _pointerY;   /* units; valid while _pointerIn */
    bool            _pointerIn;
    UIWidget       *_modal[MAX_MODAL];
    UIWidget       *_modalSavedFocus[MAX_MODAL];
    bool            _modalTookFocus[MAX_MODAL];
    int             _modalCount;
    CoreArray       _doomed;   /* UIWidget*: deleted by flushDestroyed() */
    CoreArray       _commandViews;   /* UIWidget*: watchCommands */
    UIDamage        _damage;
    UIFocusCommands _focusCommands;
    UITooltips      _tooltips;

    bool inModal(const UIWidget *w) const;
    UIWidget *keyTarget() const;
    void notifyFocusWithin(UIWidget *oldFocus, UIWidget *newFocus);
    void dispatchKey(const PlatEvent &ev);
    void deliverKey(const PlatEvent &ev);
    void dispatchKeyUp(const PlatEvent &ev);
    void modifierKey(const PlatEvent &ev);
    void dispatchText(const PlatEvent &ev);
    void dispatchMouse(const PlatEvent &ev);
    void dispatchMouseEvent(const PlatEvent &ev);
    void updateHover(UIWidget *w, int x, int y, uint32_t mods);
    void updateCursor(int x, int y);
    bool sendMouse(UIWidget *target, UIMouseEvent e, int screenX, int screenY);
    void raiseAncestors(UIWidget *w);
    void flushDestroyed();
    void paintWidget(UIWidget *w, UIPaintContext &ctx, const UIRect &damageInParent);

    UIScreen(const UIScreen &);
    UIScreen &operator=(const UIScreen &);
};

#endif /* UI_SCREEN_H */
