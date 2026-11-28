#include "ui/widgets/UIWindow.h"

#include "ui/UIScreen.h"

UIWindow::UIWindow(const char *title)
    : _title(title), _number(0), _kind(UI_FRAME_WINDOW), _closable(true), _zoomable(true),
      _resizable(true), _active(false), _zoomed(false), _content(NULL), _drag(DRAG_NONE),
      _pressed(UI_FRAME_PART_NONE), _pressedInside(false)
{
    setFocusable(true);
    setFocusScope(true);
    setRaisesOnClick(true);
}

void UIWindow::setTitle(const char *title)
{
    _title.set(title);
    invalidate();
}

void UIWindow::setNumber(int number)
{
    _number = number;
    invalidate();
}

void UIWindow::setKind(UIFrameKind kind)
{
    _kind = kind;
    if (kind == UI_FRAME_DIALOG) {
        _zoomable = false;
    }
    invalidate();
}

void UIWindow::setContent(UIWidget *content)
{
    if (_content) {
        UIWidget *old = _content;
        removeChild(old);
        delete old;
    }
    _content = content;
    if (_content) {
        addChild(_content);
        layout();
    }
}

UISize UIWindow::shadow() const
{
    const UILook *l = look();
    return l ? l->shadowSize() : UISize(0, 0);
}

UIRect UIWindow::localFrame() const
{
    UISize s = shadow();
    return UIRect(0, 0, rect().w - s.w, rect().h - s.h);
}

UIRect UIWindow::frameRect() const
{
    return localFrame().translated(rect().x, rect().y);
}

void UIWindow::setFrameRect(const UIRect &frame)
{
    UISize s = shadow();
    setRect(UIRect(frame.x, frame.y, frame.w + s.w, frame.h + s.h));
}

UIFrameInfo UIWindow::frameInfo() const
{
    UIFrameInfo info;
    info.title = _title.cStr();
    info.titleLen = _title.length();
    info.number = _number;
    info.kind = _kind;
    info.state = _drag == DRAG_FRAME                        ? UI_FRAME_DRAGGING
               : _active                                    ? UI_FRAME_ACTIVE
                                                            : UI_FRAME_INACTIVE;
    info.closable = _closable;
    info.zoomable = _zoomable;
    info.resizable = _resizable;
    info.zoomed = _zoomed;
    info.pressed = _pressedInside ? _pressed : UI_FRAME_PART_NONE;
    return info;
}

void UIWindow::layout()
{
    const UILook *l = look();
    if (_content && l) {
        _content->setRect(l->clientRect(localFrame()));
    }
}

void UIWindow::convertUnits(const UIStyleChange &change)
{
    UISize oldShadow = change.from ? change.from->shadowSize() : UISize(0, 0);
    UIRect frame(rect().x, rect().y, rect().w - oldShadow.w, rect().h - oldShadow.h);
    UIWidget::convertUnits(change);
    _restoreFrame = change.units.rect(_restoreFrame);
    setFrameRect(change.units.rect(frame));   /* with the new look's shadow */
}

bool UIWindow::containsPoint(int x, int y) const
{
    return localFrame().contains(x, y);   /* the shadow lets clicks through */
}

void UIWindow::paint(UIPaintContext &ctx)
{
    UIFrameInfo info = frameInfo();
    ctx.look->paintShadow(ctx, localFrame());
    ctx.look->paintFrame(ctx, localFrame(), info);
}

/* ---- Activation -------------------------------------------------------- */

void UIWindow::onFocusWithinChanged(bool inside)
{
    UIScreen *s = screen();

    /* Losing the focus to a menu, a drop-down list or nowhere keeps the
     * window active, as in the classic look; another window, a dialog or
     * a dock panel takes the activation. */
    if (!inside && s && !s->activationLeft(this)) {
        return;
    }
    if (_active != inside) {
        _active = inside;
        invalidate();
    }
}

void UIWindow::onFocusChanged(bool focused)
{
    UIScreen *s = screen();
    /* Focus given to the window itself goes on to its first control; with
     * nothing focusable inside, the window keeps it. */
    if (focused && s && s->focusFirstIn(this)) {
        return;
    }
    invalidate();
}

/* ---- Geometry changes -------------------------------------------------- */

UISize UIWindow::titleKeep() const
{
    const UILook *l = look();
    return l ? UISize(4 * l->charWidth(), l->lineHeight()) : UISize(4, 1);
}

UIRect UIWindow::clampToParent(const UIRect &frame) const
{
    return parent() ? UIFrameDrag::keepReachable(frame, parent()->localRect(), titleKeep())
                    : frame;
}

void UIWindow::fitToParent()
{
    UIRect area;
    if (!parent()) {
        return;
    }
    area = parent()->localRect();
    if (area.empty()) {
        return;   /* passing through no size (a layout being rebuilt): keep the frame */
    }
    if (_zoomed) {
        setFrameRect(area);
        return;
    }
    setFrameRect(UIFrameDrag::keepReachable(frameRect(), area, titleKeep()));
}

void UIWindow::zoom()
{
    UIRect area;
    if (!parent() || !_zoomable) {
        return;
    }
    area = parent()->localRect();
    if (_zoomed) {
        _zoomed = false;
        setFrameRect(_restoreFrame);
    } else {
        _restoreFrame = frameRect();
        _zoomed = true;
        /* A zoomed window covers the whole area; its shadow falls outside. */
        setFrameRect(area);
    }
}

bool UIWindow::canClose()
{
    return true;
}

void UIWindow::close()
{
    UIScreen *s = screen();
    UIWidget *desk = parent();
    bool wasActive = _active;

    if (!s || !_closable || !canClose()) {
        return;
    }
    s->destroyLater(this);
    /* The next window of the stack becomes the active one. */
    if (wasActive && desk && desk->lastChild()) {
        desk->lastChild()->setFocus();
    }
}

/* ---- Controls: hotkeys and the default button ------------------------- */

/* Activates the control of this window with hotkey `cp`, if any. */
static bool runHotkey(UIWidget *window, uint32_t cp)
{
    uint32_t key = UIHotkeyLabel::fold(cp);
    UIWidget *w = window->findHotkey(key);
    if (w) {
        w->activateHotkey(key);
    }
    return w != NULL;
}

bool UIWindow::onKey(const UIKeyEvent &e)
{
    const uint32_t others = PLAT_MOD_CTRL | PLAT_MOD_SUPER;
    if (_drag == DRAG_FRAME && e.scancode == PLAT_SCANCODE_ESCAPE) {
        endDrag(true);   /* back where it was */
        return true;
    }
    if ((e.modifiers & PLAT_MOD_ALT) && !(e.modifiers & others) && PLAT_KEY_IS_CHAR(e.key)) {
        return runHotkey(this, e.key);
    }
    if ((e.scancode == PLAT_SCANCODE_RETURN || e.scancode == PLAT_SCANCODE_KP_ENTER) &&
        !(e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT))) {
        UIWidget *w = findDefaultAction();
        if (w) {
            w->activate();
            return true;
        }
    }
    return false;
}

bool UIWindow::onText(uint32_t codepoint, uint32_t modifiers)
{
    if (modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT)) {
        return false;   /* the echo of a shortcut */
    }
    return runHotkey(this, codepoint);
}

/* ---- Mouse ------------------------------------------------------------- */

/* The frame parts a window resizes from, and the edges they move. */
static const struct ResizePart {
    UIFramePart part;
    unsigned    edges;
} RESIZE_PARTS[] = {
    { UI_FRAME_PART_RESIZE_LEFT, UIFrameDrag::EDGE_LEFT },
    { UI_FRAME_PART_RESIZE_RIGHT, UIFrameDrag::EDGE_RIGHT },
    { UI_FRAME_PART_RESIZE_BOTTOM, UIFrameDrag::EDGE_BOTTOM },
    { UI_FRAME_PART_RESIZE_BOTTOM_LEFT, UIFrameDrag::EDGE_LEFT | UIFrameDrag::EDGE_BOTTOM },
    { UI_FRAME_PART_RESIZE_BOTTOM_RIGHT, UIFrameDrag::EDGE_RIGHT | UIFrameDrag::EDGE_BOTTOM },
};

/* The edges a frame part resizes; 0 = none (or the title, which moves). */
static unsigned edgesOf(UIFramePart part)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(RESIZE_PARTS); i++) {
        if (RESIZE_PARTS[i].part == part) {
            return RESIZE_PARTS[i].edges;
        }
    }
    return 0;
}

PlatCursor UIWindow::cursorAt(int x, int y) const
{
    const UILook *l = look();
    UIFramePart part;
    if (_frameDrag.active()) {
        return _frameDrag.cursor();
    }
    if (!l || _zoomed || _drag != DRAG_NONE) {
        return PLAT_CURSOR_ARROW;
    }
    part = l->framePartAt(localFrame(), frameInfo(), x, y);
    if (part == UI_FRAME_PART_TITLE) {
        return PLAT_CURSOR_MOVE;
    }
    return edgesOf(part) ? UIFrameDrag::cursorFor(edgesOf(part)) : PLAT_CURSOR_ARROW;
}

void UIWindow::endDrag(bool cancelled)
{
    if (cancelled && _frameDrag.active()) {
        setFrameRect(_frameDrag.startFrame());
    }
    _frameDrag.end();
    _drag = DRAG_NONE;
    _pressed = UI_FRAME_PART_NONE;
    _pressedInside = false;
    invalidate();
}

bool UIWindow::onMouse(const UIMouseEvent &e)
{
    const UILook *l = look();
    UIFrameInfo info = frameInfo();
    UIRect frame = localFrame();
    UIPoint inParent(e.x + rect().x, e.y + rect().y);

    if (!l) {
        return false;
    }
    switch (e.kind) {
    case UI_MOUSE_DOWN: {
        UIFramePart part = l->framePartAt(frame, info, e.x, e.y);
        unsigned edges = edgesOf(part);
        if (e.button != PLAT_MOUSE_LEFT) {
            return part != UI_FRAME_PART_CLIENT;
        }
        if (part == UI_FRAME_PART_TITLE && e.clicks == 2) {
            zoom();
            return true;
        }
        if ((part == UI_FRAME_PART_TITLE || edges) && !_zoomed) {
            _drag = DRAG_FRAME;
            _frameDrag.begin(frameRect(), inParent, edges);
        } else if (part == UI_FRAME_PART_CLOSE || part == UI_FRAME_PART_ZOOM) {
            _drag = DRAG_BUTTON;
            _pressed = part;
            _pressedInside = true;
        } else {
            return part != UI_FRAME_PART_CLIENT && part != UI_FRAME_PART_NONE;
        }
        invalidate();
        return true;
    }
    case UI_MOUSE_MOVE:
        if (_drag == DRAG_FRAME) {
            UISize least = l->minWindowSize();
            UIRect f = _frameDrag.frameAt(inParent, UISize(CORE_MAX(least.w, _minSize.w),
                                                           CORE_MAX(least.h, _minSize.h)));
            setFrameRect(_frameDrag.moving() ? clampToParent(f) : f);
            return true;
        }
        if (_drag == DRAG_BUTTON) {
            bool inside = l->framePartAt(frame, info, e.x, e.y) == _pressed;
            if (inside != _pressedInside) {
                _pressedInside = inside;
                invalidate();
            }
            return true;
        }
        return false;
    case UI_MOUSE_UP: {
        UIFramePart button = _drag == DRAG_BUTTON && _pressedInside ? _pressed
                                                                    : UI_FRAME_PART_NONE;
        if (_drag == DRAG_NONE) {
            return false;
        }
        endDrag(false);
        if (button == UI_FRAME_PART_CLOSE) {
            close();
        } else if (button == UI_FRAME_PART_ZOOM) {
            zoom();
        }
        return true;
    }
    default:
        return false;
    }
}
