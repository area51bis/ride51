#include "ui/UIScreen.h"

#include <string.h>

UIScreen::UIScreen(UISurface *surface, UILook *look, const UITheme &theme)
    : _surface(surface), _look(look), _theme(theme), _commands(NULL), _loop(NULL),
      _modalRuns(0), _clipboard(&_memoryClipboard), _chooserFolder(&_ownFolder), _gpu(false),
      _root(NULL),
      _focus(NULL), _hover(NULL),
      _capture(NULL), _grab(NULL), _cursor(PLAT_CURSOR_ARROW), _modifiers(0), _pointerX(0),
      _pointerY(0), _pointerIn(false), _modalCount(0), _focusCommands(this),
      _tooltips(this)
{
    core_array_init(&_doomed, sizeof(UIWidget *));
    core_array_init(&_commandViews, sizeof(UIWidget *));
    if (_look) {
        _look->applyTheme(_theme);
    }
}

UIScreen::~UIScreen()
{
    setRoot(NULL);
    flushDestroyed();
    core_array_fini(&_doomed);
    core_array_fini(&_commandViews);
}

void UIScreen::setRoot(UIWidget *root)
{
    UISize size = _surface->sizeUnits();

    CORE_VERIFY(_modalRuns == 0);   /* the run's widgets live in the old tree */
    if (_root) {
        UIWidget *old = _root;
        forgetSubtree(old);
        _modalCount = 0;
        old->_screen = NULL;   /* detached: its destructor must not call back */
        _root = NULL;
        delete old;
    }
    _root = root;
    if (_root) {
        CORE_ASSERT(!_root->parent());
        _root->_screen = this;
        _root->_rect = UIRect(0, 0, size.w, size.h);
        _root->layoutSubtree();
        damageAll();
    }
}

void UIScreen::setCommands(UICommandTable *commands)
{
    _commands = commands;
    if (commands) {
        _focusCommands.addStandardCommands(*commands);
        _focusCommands.takeStandardCommands(*commands);   /* a screen created again */
    }
}

void UIScreen::setClipboard(UIClipboard *clipboard)
{
    _clipboard = clipboard ? clipboard : &_memoryClipboard;
}

void UIScreen::setTheme(const UITheme &theme)
{
    _theme = theme;
    if (_look) {
        _look->applyTheme(_theme);
    }
    if (_root) {
        _root->layoutSubtree();   /* the look's metrics may have changed */
    }
    damageAll();
}

void UIScreen::setStyle(UISurface *surface, UILook *look)
{
    UIStyleChange change(UIUnitConversion(_surface->unitWidth(), surface->unitWidth(),
                                          _surface->unitHeight(), surface->unitHeight()),
                         _look, look);
    UISize size = surface->sizeUnits();

    CORE_VERIFY(_modalRuns == 0);
    _tooltips.hide();
    _surface = surface;
    _look = look;
    if (_look) {
        _look->applyTheme(_theme);
    }
    if (_root) {
        _root->convertUnits(change);
        _root->_rect = UIRect(0, 0, size.w, size.h);
        _root->layoutSubtree();
    }
    damageAll();
}

void UIScreen::damageAll()
{
    UISize size = _surface->sizeUnits();
    _damage.clear();
    _damage.add(UIRect(0, 0, size.w, size.h));
}

void UIScreen::resize(int widthPx, int heightPx)
{
    UISize size;

    _surface->resize(widthPx, heightPx);
    size = _surface->sizeUnits();
    if (_root) {
        _root->_rect = UIRect(0, 0, size.w, size.h);
        _root->layoutSubtree();
    }
    damageAll();
}

/* ---- Modal widgets and deferred destruction ---------------------------- */

bool UIScreen::inModal(const UIWidget *w) const
{
    UIWidget *m = modal();
    return !m || (w && (w == m || m->isAncestorOf(w)));
}

void UIScreen::pushModal(UIWidget *w, bool takeFocus)
{
    CORE_VERIFY(_modalCount < MAX_MODAL);
    _modalSavedFocus[_modalCount] = _focus;
    _modalTookFocus[_modalCount] = takeFocus;
    _modal[_modalCount++] = w;
    _capture = NULL;
    /* A dialog takes the focus; a menu leaves it where it is (keys go to
     * the menu anyway, see dispatchKey), so the widget does not see it go
     * and come back. */
    if (takeFocus && !inModal(_focus) && !setFocus(w)) {
        setFocus(NULL);
    }
}

void UIScreen::popModal(UIWidget *w)
{
    int i;
    for (i = _modalCount - 1; i >= 0; i--) {
        if (_modal[i] == w) {
            UIWidget *restore = _modalSavedFocus[i];
            size_t tail = (size_t)(_modalCount - i - 1);
            memmove(&_modal[i], &_modal[i + 1], tail * sizeof _modal[0]);
            memmove(&_modalSavedFocus[i], &_modalSavedFocus[i + 1],
                    tail * sizeof _modalSavedFocus[0]);
            memmove(&_modalTookFocus[i], &_modalTookFocus[i + 1], tail * sizeof _modalTookFocus[0]);
            _modalCount--;
            if (i == _modalCount && restore) {   /* the topmost modal closed */
                setFocus(restore);
            }
            return;
        }
    }
}

UIWidget *UIScreen::commandFocus() const
{
    UIWidget *f = _focus;
    int i;
    for (i = _modalCount - 1; i >= 0 && !_modalTookFocus[i]; i--) {
        f = _modalSavedFocus[i];
    }
    return f;
}

bool UIScreen::runModal(UIWidget *w, const bool *done)
{
    bool running;

    CORE_VERIFY(_loop != NULL && w->screen() == this);
    pushModal(w, true);
    _modalRuns++;
    running = app_loop_run_nested(_loop, done);
    _modalRuns--;
    popModal(w);
    return running;
}

void UIScreen::destroyLater(UIWidget *w)
{
    if (w->parent()) {
        w->parent()->removeChild(w);
    }
    popModal(w);
    core_array_append(&_doomed, &w);
}

void UIScreen::flushDestroyed()
{
    if (_modalRuns > 0) {
        return;   /* a handler below the modal run may belong to a doomed widget */
    }
    while (_doomed.count > 0) {
        UIWidget *w = *CORE_ARRAY_AT(&_doomed, UIWidget *, _doomed.count - 1);
        _doomed.count--;
        delete w;   /* already detached: no callbacks into the screen */
    }
}

/* ---- Focus ------------------------------------------------------------- */

static bool canTakeFocus(const UIWidget *w)
{
    return w->focusable() && w->visibleOnScreen() && w->effectivelyEnabled();
}

static bool contains(const UIWidget *a, const UIWidget *w)
{
    return w && (a == w || a->isAncestorOf(w));
}

/* Tells every widget whose subtree gained or lost the focus. */
void UIScreen::notifyFocusWithin(UIWidget *oldFocus, UIWidget *newFocus)
{
    UIWidget *a;
    for (a = oldFocus; a; a = a->parent()) {
        if (!contains(a, newFocus)) {
            a->onFocusWithinChanged(false);
        }
    }
    for (a = newFocus; a; a = a->parent()) {
        if (!contains(a, oldFocus)) {
            a->onFocusWithinChanged(true);
        }
    }
}

bool UIScreen::setFocus(UIWidget *w)
{
    UIWidget *old = _focus;

    if (w && (!canTakeFocus(w) || w->screen() != this || !inModal(w))) {
        return false;
    }
    if (w == old) {
        return true;
    }
    _focus = w;
    if (old) {
        old->onFocusChanged(false);
    }
    if (w) {
        w->onFocusChanged(true);
    }
    notifyFocusWithin(old, w);
    return true;
}

/* Depth-first collection of the focusable widgets of a scope, in tab order.
 * Nested focus scopes (e.g. a window inside the desktop) are not entered. */
static void collectFocusable(UIWidget *w, UIWidget *scope, CoreArray *out)
{
    UIWidget *c;
    if (!w->visible() || !w->enabled()) {
        return;
    }
    if (w != scope && canTakeFocus(w)) {
        core_array_append(out, &w);
    }
    if (w != scope && w->isFocusScope()) {
        return;
    }
    for (c = w->firstChild(); c; c = c->nextSibling()) {
        collectFocusable(c, scope, out);
    }
}

void UIScreen::focusNext(bool forward)
{
    UIWidget *top = modal() ? modal() : _root;
    UIWidget *scope = _focus ? _focus : top;
    CoreArray list;
    size_t i, count, current = (size_t)-1;

    if (!_root) {
        return;
    }
    while (scope && scope != top && !scope->isFocusScope()) {
        scope = scope->parent();
    }
    if (_focus == scope && scope != top) {
        scope = scope->parent() ? scope->parent() : top;   /* the scope itself has focus */
    }
    core_array_init(&list, sizeof(UIWidget *));
    collectFocusable(scope, scope, &list);
    count = list.count;
    for (i = 0; i < count; i++) {
        if (*CORE_ARRAY_AT(&list, UIWidget *, i) == _focus) {
            current = i;
        }
    }
    if (count > 0) {
        size_t next = current == (size_t)-1 ? (forward ? 0 : count - 1)
                    : forward ? (current + 1) % count
                    : (current + count - 1) % count;
        setFocus(*CORE_ARRAY_AT(&list, UIWidget *, next));
    }
    core_array_fini(&list);
}

bool UIScreen::focusFirstIn(UIWidget *scope)
{
    CoreArray list;
    bool done = false;

    core_array_init(&list, sizeof(UIWidget *));
    collectFocusable(scope, scope, &list);
    if (list.count > 0) {
        done = setFocus(*CORE_ARRAY_AT(&list, UIWidget *, 0));
    }
    core_array_fini(&list);
    return done;
}

void UIScreen::setInputGrab(UIWidget *w)
{
    _grab = w;
    if (w) {
        _capture = NULL;
        setFocus(w);
    }
}

void UIScreen::forgetSubtree(UIWidget *w)
{
    UIWidget *a;
    int i;

    /* No callbacks into the subtree: it may be in the middle of its
     * destructor. Ancestors outside it are notified that focus left. */
    if (_focus && contains(w, _focus)) {
        _focus = NULL;
        for (a = w->parent(); a; a = a->parent()) {
            a->onFocusWithinChanged(false);
        }
    }
    if (_hover && contains(w, _hover)) {
        _hover = NULL;
    }
    if (_capture && contains(w, _capture)) {
        _capture = NULL;
    }
    if (_grab && contains(w, _grab)) {
        _grab = NULL;
    }
    _tooltips.forget(w);
    for (i = (int)_commandViews.count - 1; i >= 0; i--) {
        if (contains(w, *CORE_ARRAY_AT(&_commandViews, UIWidget *, (size_t)i))) {
            core_array_remove(&_commandViews, (size_t)i);
        }
    }
    for (i = 0; i < _modalCount; i++) {
        if (_modalSavedFocus[i] && contains(w, _modalSavedFocus[i])) {
            _modalSavedFocus[i] = NULL;   /* nothing to give the focus back to */
        }
    }
    for (i = _modalCount - 1; i >= 0; i--) {
        if (contains(w, _modal[i])) {
            popModal(_modal[i]);
        }
    }
}

bool UIScreen::activationLeft(const UIWidget *w) const
{
    const UIWidget *a;
    if (!_focus || contains(w, _focus)) {
        return false;
    }
    for (a = _focus; a; a = a->parent()) {
        if (a->isTransient()) {
            return false;
        }
    }
    return true;
}

/* ---- Hit testing ------------------------------------------------------- */

UIWidget *UIScreen::widgetAt(int x, int y) const
{
    UIWidget *w = _root;
    if (!w || !w->visible() || !w->rect().contains(x, y)) {
        return NULL;
    }
    for (;;) {
        UIWidget *c;
        x -= w->rect().x;
        y -= w->rect().y;
        c = w->childAt(x, y);
        if (!c) {
            return w;
        }
        w = c;
    }
}

/* ---- Event dispatch ---------------------------------------------------- */

bool UIScreen::handleEvent(const PlatEvent &in)
{
    bool consumed = true;
    PlatEvent ev = in;
    /* the keys held, not the locks' states: Esc with Num Lock on is Esc */
    ev.modifiers &= ~(uint32_t)(PLAT_MOD_CAPSLOCK | PLAT_MOD_NUMLOCK);

    switch (ev.type) {
    case PLAT_EVENT_RESIZE:
        resize(ev.as.resize.width, ev.as.resize.height);
        break;
    case PLAT_EVENT_KEY_DOWN:
        modifierKey(ev);
        dispatchKey(ev);
        break;
    case PLAT_EVENT_TEXT:
        dispatchText(ev);
        break;
    case PLAT_EVENT_MOUSE_MOVE:
    case PLAT_EVENT_MOUSE_DOWN:
    case PLAT_EVENT_MOUSE_UP:
    case PLAT_EVENT_MOUSE_WHEEL:
        dispatchMouse(ev);
        break;
    case PLAT_EVENT_MOUSE_LEAVE:
        updateHover(NULL, 0, 0, ev.modifiers);
        _cursor = PLAT_CURSOR_ARROW;
        _pointerIn = false;
        _tooltips.pointerMoved(NULL, 0, 0);
        break;
    case PLAT_EVENT_FOCUS_OUT:
        _capture = NULL;   /* a drag cannot continue without the window */
        _tooltips.hide();
        break;
    case PLAT_EVENT_KEY_UP:
        modifierKey(ev);
        dispatchKeyUp(ev);
        break;
    case PLAT_EVENT_FOCUS_IN:
        break;
    case PLAT_EVENT_CLOSE:
    case PLAT_EVENT_WAKE:
    case PLAT_EVENT_NONE:
        consumed = false;
        break;
    }
    flushDestroyed();
    return consumed;
}

/* Shift+F10 (unless a command has it) and the Menu key open the focused widget's context
 * menu. */
static bool isContextMenuKey(const UIKeyEvent &e)
{
    uint32_t mods = e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT);
    return (e.scancode == PLAT_SCANCODE_F10 && mods == PLAT_MOD_SHIFT) ||
           (e.scancode == PLAT_SCANCODE_APPLICATION && mods == 0);
}

bool UIScreen::openContextMenu(UIWidget *w, int x, int y, bool keyboard)
{
    UIWidget *m = modal();
    for (; w; w = w == m ? NULL : w->parent()) {   /* bubbling stops at a modal */
        UIPoint p = keyboard ? w->contextMenuPoint() : UIPoint(x, y);
        if (!keyboard) {
            UIPoint o = w->screenOrigin();
            p = UIPoint(x - o.x, y - o.y);
        }
        if (w->effectivelyEnabled() && w->onContextMenu(p.x, p.y, keyboard)) {
            return true;
        }
    }
    return false;
}

/* Where keys and text start: the focus, or the modal widget when the
 * focus lies outside it (an open menu). */
UIWidget *UIScreen::keyTarget() const
{
    UIWidget *m = modal();
    if (m && !inModal(_focus)) {
        return m;
    }
    return _focus ? _focus : _root;
}

/* The key, then what the tooltip it hid was no longer counts (UITooltips::hiddenByKey). */
void UIScreen::dispatchKey(const PlatEvent &ev)
{
    deliverKey(ev);
    _tooltips.keyHandled();
}

void UIScreen::deliverKey(const PlatEvent &ev)
{
    UIWidget *m = modal();
    UIWidget *start = keyTarget();
    UIKeyEvent e;
    UIWidget *w;

    e.scancode = ev.as.key.scancode;
    e.key = ev.as.key.key;
    e.modifiers = ev.modifiers;
    e.repeat = ev.as.key.repeat;
    _tooltips.hide();
    for (w = start; w; w = w == m ? NULL : w->parent()) {   /* bubbling stops at a modal */
        if (w->effectivelyEnabled() && w->onKey(e)) {
            return;
        }
    }
    /* Unhandled keys: command shortcuts (not while a modal widget is up; a command's key
     * before the context menu's: IntelliJ's Run is Shift+F10), the context menu, then Tab
     * moves the focus. */
    if (!m && _commands) {
        UICommandId id = _commands->findShortcut(e.key, e.modifiers);
        if (!id.empty() && _commands->execute(id)) {
            return;
        }
    }
    if (isContextMenuKey(e) && openContextMenu(start, 0, 0, true)) {
        return;
    }
    if (e.scancode == PLAT_SCANCODE_TAB && !(e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT))) {
        focusNext((e.modifiers & PLAT_MOD_SHIFT) == 0);
    }
}

/* Releases go where presses go, without shortcuts (an emulator's
 * keyboard needs them). */
void UIScreen::dispatchKeyUp(const PlatEvent &ev)
{
    UIWidget *m = modal();
    UIKeyEvent e;
    UIWidget *w;
    e.scancode = ev.as.key.scancode;
    e.key = ev.as.key.key;
    e.modifiers = ev.modifiers;
    e.repeat = false;
    for (w = keyTarget(); w; w = w == m ? NULL : w->parent()) {
        if (w->effectivelyEnabled() && w->onKeyUp(e)) {
            return;
        }
    }
}

void UIScreen::dispatchText(const PlatEvent &ev)
{
    UIWidget *m = modal();
    UIWidget *w;
    for (w = keyTarget(); w; w = w == m ? NULL : w->parent()) {
        if (w->effectivelyEnabled() && w->onText(ev.as.text.codepoint, ev.modifiers)) {
            return;
        }
    }
}

/* Delivers `e` to `target` in its local coordinates, then to its ancestors
 * while unhandled (not beyond a modal widget). (screenX, screenY) is the
 * pointer in screen units. */
bool UIScreen::sendMouse(UIWidget *target, UIMouseEvent e, int screenX, int screenY)
{
    UIWidget *m = modal();
    UIWidget *w;
    for (w = target; w; w = w == m ? NULL : w->parent()) {
        UIPoint origin = w->screenOrigin();
        e.x = screenX - origin.x;
        e.y = screenY - origin.y;
        if (w->effectivelyEnabled() && w->onMouse(e)) {
            return true;
        }
    }
    return false;
}

void UIScreen::updateHover(UIWidget *w, int x, int y, uint32_t mods)
{
    UIMouseEvent e;
    UIWidget *old = _hover;

    if (w == old) {
        return;
    }
    memset(&e, 0, sizeof e);
    e.modifiers = mods;
    _hover = w;
    if (old) {
        UIPoint o = old->screenOrigin();
        e.kind = UI_MOUSE_LEAVE;
        e.x = x - o.x;
        e.y = y - o.y;
        old->onMouse(e);   /* hover notifications do not bubble */
    }
    if (w) {
        UIPoint o = w->screenOrigin();
        e.kind = UI_MOUSE_ENTER;
        e.x = x - o.x;
        e.y = y - o.y;
        w->onMouse(e);
    }
}

void UIScreen::raiseAncestors(UIWidget *w)
{
    for (; w && w->parent(); w = w->parent()) {
        if (w->raisesOnClick()) {
            w->parent()->raiseChild(w);
        }
    }
}

void UIScreen::updateCursor(int x, int y)
{
    UIWidget *w = _capture ? _capture : widgetAt(x, y);
    UIPoint o;
    if (w && !inModal(w)) {
        w = modal();
    }
    if (!w) {
        _cursor = PLAT_CURSOR_ARROW;
        return;
    }
    o = w->screenOrigin();
    _cursor = w->cursorAt(x - o.x, y - o.y);
}

void UIScreen::dispatchMouse(const PlatEvent &ev)
{
    _modifiers = ev.modifiers;
    _pointerX = (ev.type == PLAT_EVENT_MOUSE_WHEEL ? ev.as.wheel.x : ev.as.mouse.x) /
                _surface->unitWidth();
    _pointerY = (ev.type == PLAT_EVENT_MOUSE_WHEEL ? ev.as.wheel.y : ev.as.mouse.y) /
                _surface->unitHeight();
    _pointerIn = true;
    dispatchMouseEvent(ev);
    updateCursor(_pointerX, _pointerY);
}

/* A key's event: the modifiers held after it (the platform gives those
 * before it: a Ctrl press has no Ctrl yet), and a modifier's press or
 * release asks the widget under the pointer for its cursor again. */
void UIScreen::modifierKey(const PlatEvent &ev)
{
    static const struct {
        PlatScancode key;
        uint32_t     mod;
    } MODIFIERS[] = {
        { PLAT_SCANCODE_LCTRL, PLAT_MOD_CTRL },   { PLAT_SCANCODE_RCTRL, PLAT_MOD_CTRL },
        { PLAT_SCANCODE_LSHIFT, PLAT_MOD_SHIFT }, { PLAT_SCANCODE_RSHIFT, PLAT_MOD_SHIFT },
        { PLAT_SCANCODE_LALT, PLAT_MOD_ALT },
    };
    size_t i;
    _modifiers = ev.modifiers;
    for (i = 0; i < CORE_ARRAY_COUNT(MODIFIERS); i++) {
        if (ev.as.key.scancode == MODIFIERS[i].key) {
            _modifiers = ev.type == PLAT_EVENT_KEY_DOWN ? _modifiers | MODIFIERS[i].mod
                                                        : _modifiers & ~MODIFIERS[i].mod;
            if (_pointerIn) {
                updateCursor(_pointerX, _pointerY);
            }
            return;
        }
    }
}

void UIScreen::dispatchMouseEvent(const PlatEvent &ev)
{
    bool wheel = ev.type == PLAT_EVENT_MOUSE_WHEEL;
    int x = (wheel ? ev.as.wheel.x : ev.as.mouse.x) / _surface->unitWidth();
    int y = (wheel ? ev.as.wheel.y : ev.as.mouse.y) / _surface->unitHeight();
    UIWidget *under = _grab ? _grab : widgetAt(x, y);   /* all to who captured it */
    UIWidget *target;
    UIMouseEvent e;

    /* With a modal widget up, everything outside it is redirected to it. */
    if (!inModal(under)) {
        under = modal();
    }
    target = _capture ? _capture : under;
    if (!_capture) {
        updateHover(under, x, y, ev.modifiers);
    }
    if (ev.type == PLAT_EVENT_MOUSE_MOVE) {
        /* (a drag inside a tooltip to go into keeps it) */
        _tooltips.pointerMoved(!_capture ? under : _tooltips.holds(_capture) ? _capture : NULL,
                               x, y);
    } else if (!_tooltips.holds(target)) {   /* (inside one to go into: its own click) */
        _tooltips.hide();
    }
    memset(&e, 0, sizeof e);
    e.modifiers = ev.modifiers;
    e.pixelX = wheel ? ev.as.wheel.x : ev.as.mouse.x;
    e.pixelY = wheel ? ev.as.wheel.y : ev.as.mouse.y;
    if (ev.type == PLAT_EVENT_MOUSE_MOVE) {
        e.moveX = ev.as.mouse.dx;
        e.moveY = ev.as.mouse.dy;
    }


    switch (ev.type) {
    case PLAT_EVENT_MOUSE_DOWN: {
        UIWidget *f;
        e.kind = UI_MOUSE_DOWN;
        e.button = ev.as.mouse.button;
        e.clicks = ev.as.mouse.clicks;
        if (!target) {
            return;
        }
        raiseAncestors(target);
        /* Click to focus: the nearest focusable widget at the pointer. */
        for (f = target; f && !canTakeFocus(f); f = f->parent()) {
        }
        if (f) {
            setFocus(f);
        }
        _capture = target;
        if (!sendMouse(target, e, x, y) && e.button == PLAT_MOUSE_RIGHT &&
            openContextMenu(target, x, y, false)) {
            _capture = NULL;   /* the menu session takes the rest of the click */
        }
        break;
    }
    case PLAT_EVENT_MOUSE_UP:
        e.kind = UI_MOUSE_UP;
        e.button = ev.as.mouse.button;
        _capture = NULL;
        if (target) {
            sendMouse(target, e, x, y);
        }
        /* The handler may have changed the tree (e.g. closed a window). */
        under = _grab ? _grab : widgetAt(x, y);
        updateHover(inModal(under) ? under : modal(), x, y, ev.modifiers);
        break;
    case PLAT_EVENT_MOUSE_WHEEL:
        e.kind = UI_MOUSE_WHEEL;
        e.wheelDx = ev.as.wheel.dx;
        e.wheelDy = ev.as.wheel.dy;
        if (under) {
            sendMouse(under, e, x, y);
        }
        break;
    default:
        e.kind = UI_MOUSE_MOVE;
        if (target) {
            sendMouse(target, e, x, y);
        }
        break;
    }
}

/* ---- Painting ---------------------------------------------------------- */

void UIScreen::paintWidget(UIWidget *w, UIPaintContext &ctx, const UIRect &damageInParent)
{
    UIWidget *c;
    UIRect localDamage;
    const UITheme *theme;

    if (!w->visible() || !w->rect().intersects(damageInParent)) {
        return;
    }
    theme = ctx.theme;
    ctx.painter->pushFrame(w->rect());
    w->paint(ctx);
    localDamage = damageInParent.translated(-w->rect().x, -w->rect().y);
    ctx.theme = w->childTheme(theme, ctx.look);
    for (c = w->firstChild(); c; c = c->nextSibling()) {
        paintWidget(c, ctx, localDamage);
    }
    ctx.theme = theme;
    ctx.painter->popFrame();
}

void UIScreen::watchCommands(UIWidget *w)
{
    size_t i;
    for (i = 0; i < _commandViews.count; i++) {
        if (*CORE_ARRAY_AT(&_commandViews, UIWidget *, i) == w) {
            return;
        }
    }
    core_array_append(&_commandViews, &w);
}

void UIScreen::refreshCommandViews()
{
    size_t i;
    for (i = 0; i < _commandViews.count; i++) {
        (*CORE_ARRAY_AT(&_commandViews, UIWidget *, i))->refreshCommandState();
    }
}

void UIScreen::paint()
{
    UIPaintContext ctx;
    int i;

    flushDestroyed();
    refreshCommandViews();
    if (!_root) {
        _damage.clear();
        return;
    }
    ctx.painter = _surface->painter();
    ctx.theme = &_theme;
    ctx.look = _look;
    for (i = 0; i < _damage.count(); i++) {
        ctx.painter->begin(_damage.rect(i));
        paintWidget(_root, ctx, _damage.rect(i));
    }
    _damage.clear();
}

void UIScreen::render(PlatWindow *window)
{
    refreshCommandViews();
    if (!needsPaint()) {
        return;
    }
    paint();
    _surface->present(window);
}
