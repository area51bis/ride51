#include "ui/widgets/UIPictureView.h"

#include "ui/UIScreen.h"

#include <string.h>

UIPictureListener::~UIPictureListener()
{
}

void UIPictureListener::pictureKeyRepeat(PlatScancode scancode)
{
    CORE_UNUSED(scancode);
}

UIPictureView::UIPictureView()
    : _listener(NULL), _passCount(0), _pointerHidden(false), _gpuPainted(false), _buttons(0)
{
    memset(_held, 0, sizeof _held);
    setFocusable(true);
    addPassKey(PLAT_SCANCODE_RCTRL, 0);
}

void UIPictureView::addPassKey(PlatScancode scancode, uint32_t modifiers)
{
    CORE_VERIFY(_passCount < MAX_PASS);
    _pass[_passCount].scancode = scancode;
    _pass[_passCount].modifiers = modifiers;
    _passCount++;
}

bool UIPictureView::passes(const UIKeyEvent &e) const
{
    const uint32_t mods = PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT | PLAT_MOD_SUPER;
    int i;
    for (i = 0; i < _passCount; i++) {
        if (_pass[i].scancode == e.scancode && _pass[i].modifiers == (e.modifiers & mods)) {
            return true;
        }
    }
    return false;
}

void UIPictureView::setImage(const UIImage &image)
{
    UIScreen *s = screen();
    bool      same = _gpuPainted && s != NULL && s->gpu() && image.width == _image.width &&
                image.height == _image.height && image.aspectW == _image.aspectW &&
                image.aspectH == _image.aspectH && image.backdrop == _image.backdrop;
    _image = image;
    if (same) {
        s->updatePicture(image);   /* the GPU's alone: nothing of the window changes */
    } else {
        invalidate();
    }
}

UISize UIPictureView::naturalSize() const
{
    const UIScreen *s = screen();
    int uw = s ? s->surface()->unitWidth() : 1, uh = s ? s->surface()->unitHeight() : 1;
    int w = _image.width, h = _image.height;
    if (_image.empty()) {
        return UISize(0, 0);
    }
    if (_image.aspectW > 0 && _image.aspectH > 0) {
        h = (w * _image.aspectH + _image.aspectW - 1) / _image.aspectW;
    }
    return UISize((w + uw - 1) / uw, (h + uh - 1) / uh);
}

void UIPictureView::paint(UIPaintContext &ctx)
{
    UIScreen *s = screen();
    UIImage   image = _image;
    _gpuPainted = s != NULL && s->gpu() && !image.empty();
    if (_gpuPainted) {
        image.gpu = true;
        image.placed = s->surface()->picturePlace();
        s->updatePicture(image);
    }
    ctx.painter->drawImage(localRect(), image);
}

void UIPictureView::setHeld(PlatScancode sc, bool on)
{
    if (on) {
        _held[sc / 8] = (uint8_t)(_held[sc / 8] | (1u << (sc % 8)));
    } else {
        _held[sc / 8] = (uint8_t)(_held[sc / 8] & ~(1u << (sc % 8)));
    }
}

int UIPictureView::heldKeys() const
{
    int sc, n = 0;
    for (sc = 0; sc < PLAT_SCANCODE_COUNT; sc++) {
        n += held((PlatScancode)sc) ? 1 : 0;
    }
    return n;
}

bool UIPictureView::onKey(const UIKeyEvent &e)
{
    if (passes(e) || e.scancode <= PLAT_SCANCODE_UNKNOWN ||
        e.scancode >= PLAT_SCANCODE_COUNT) {
        return false;
    }
    if (!_listener) {
        setHeld(e.scancode, true);
    } else if (held(e.scancode)) {
        _listener->pictureKeyRepeat(e.scancode);
    } else {
        setHeld(e.scancode, true);
        _listener->pictureKey(e.scancode, true);
    }
    return true;
}

bool UIPictureView::onKeyUp(const UIKeyEvent &e)
{
    if (e.scancode <= PLAT_SCANCODE_UNKNOWN || e.scancode >= PLAT_SCANCODE_COUNT ||
        !held(e.scancode)) {
        return false;
    }
    setHeld(e.scancode, false);
    if (_listener) {
        _listener->pictureKey(e.scancode, false);
    }
    return true;
}

bool UIPictureView::onText(uint32_t codepoint, uint32_t modifiers)
{
    CORE_UNUSED(codepoint);
    CORE_UNUSED(modifiers);
    return true;   /* the keys went already */
}

void UIPictureListener::picturePoint(int x, int y)
{
    CORE_UNUSED(x);
    CORE_UNUSED(y);
}

/* The image's pixel under the window's physical pixel (px, py), or (-1, -1) off the image. */
void UIPictureView::pointAt(int px, int py, int *x, int *y) const
{
    UIScreen *s = screen();
    *x = *y = -1;
    if (s != NULL && _image.width > 0 && _image.height > 0) {
        int uw = s->surface()->unitWidth(), uh = s->surface()->unitHeight();
        UIPoint origin = screenOrigin();
        UIRect picture = uiImageFit(_image, UIRect(0, 0, rect().w * uw, rect().h * uh));
        int lx = px - origin.x * uw - picture.x, ly = py - origin.y * uh - picture.y;
        if (!picture.empty() && lx >= 0 && ly >= 0 && lx < picture.w && ly < picture.h) {
            *x = (int)((int64_t)lx * _image.width / picture.w);
            *y = (int)((int64_t)ly * _image.height / picture.h);
        }
    }
}

static unsigned buttonBit(PlatMouseButton button)
{
    static const unsigned BITS[] = { 1, 4, 2 };   /* left, middle, right */
    return (unsigned)button < CORE_ARRAY_COUNT(BITS) ? BITS[button] : 0;
}

bool UIPictureView::onMouse(const UIMouseEvent &e)
{
    UIScreen *s = screen();
    unsigned bit;
    switch (e.kind) {
    case UI_MOUSE_LEAVE:
        if (_listener) {
            _listener->picturePoint(-1, -1);
        }
        return true;
    case UI_MOUSE_MOVE:
        if (_listener) {
            int x, y;
            pointAt(e.pixelX, e.pixelY, &x, &y);
            _listener->picturePoint(x, y);
        }
        if (_listener && s && (e.moveX != 0 || e.moveY != 0)) {
            UIRect picture = uiImageFit(_image, UIRect(0, 0, rect().w * s->surface()->unitWidth(),
                                                       rect().h * s->surface()->unitHeight()));
            if (!picture.empty()) {
                _listener->pictureMotion(e.moveX, e.moveY, picture.w, picture.h);
            }
        }
        return true;
    case UI_MOUSE_DOWN:
    case UI_MOUSE_UP:
        bit = buttonBit(e.button);
        _buttons = e.kind == UI_MOUSE_DOWN ? _buttons | bit : _buttons & ~bit;
        if (_listener && bit != 0) {
            _listener->pictureButtons(_buttons);
        }
        return true;
    default:
        return false;
    }
}

void UIPictureView::releaseAll()
{
    int sc;
    for (sc = 0; sc < PLAT_SCANCODE_COUNT; sc++) {
        if (held((PlatScancode)sc)) {
            setHeld((PlatScancode)sc, false);
            if (_listener) {
                _listener->pictureKey((PlatScancode)sc, false);
            }
        }
    }
    if (_buttons != 0) {
        _buttons = 0;
        if (_listener) {
            _listener->pictureButtons(0);
        }
    }
}

void UIPictureView::onFocusChanged(bool focused)
{
    if (!focused) {
        releaseAll();
    }
}

PlatCursor UIPictureView::cursorAt(int x, int y) const
{
    CORE_UNUSED(x);
    CORE_UNUSED(y);
    return _pointerHidden ? PLAT_CURSOR_HIDDEN : PLAT_CURSOR_ARROW;
}
