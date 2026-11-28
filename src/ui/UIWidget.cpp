#include "ui/UIWidget.h"

#include "ui/UITooltipContent.h"

#include "ui/UIScreen.h"

UIWidget::UIWidget()
    : _parent(NULL), _firstChild(NULL), _lastChild(NULL), _next(NULL), _prev(NULL),
      _screen(NULL), _visible(true), _enabled(true), _focusable(false), _focusScope(false),
      _raiseOnClick(false), _transient(false)
{
}

UIWidget::~UIWidget()
{
    UIScreen *s = screen();

    /* Notify once for the whole subtree, while it is still attached. */
    if (s) {
        if (visibleOnScreen()) {
            invalidate();
        }
        s->forgetSubtree(this);
    }
    if (_parent) {
        _parent->unlink(this);
    }
    /* Children are unlinked before deletion, so they do not notify again. */
    while (_firstChild) {
        UIWidget *c = _firstChild;
        unlink(c);
        delete c;
    }
}

/* ---- Tree -------------------------------------------------------------- */

void UIWidget::linkLast(UIWidget *child)
{
    child->_parent = this;
    child->_prev = _lastChild;
    child->_next = NULL;
    if (_lastChild) {
        _lastChild->_next = child;
    } else {
        _firstChild = child;
    }
    _lastChild = child;
}

void UIWidget::unlink(UIWidget *child)
{
    CORE_ASSERT(child->_parent == this);
    if (child->_prev) {
        child->_prev->_next = child->_next;
    } else {
        _firstChild = child->_next;
    }
    if (child->_next) {
        child->_next->_prev = child->_prev;
    } else {
        _lastChild = child->_prev;
    }
    child->_parent = NULL;
    child->_next = NULL;
    child->_prev = NULL;
}

void UIWidget::addChild(UIWidget *child)
{
    CORE_ASSERT(child && !child->_parent && child != this && !child->isAncestorOf(this));
    linkLast(child);
    if (screen()) {
        child->layoutSubtree();   /* metrics from the look, now available */
    }
    child->invalidate();
}

void UIWidget::layoutSubtree()
{
    UIWidget *c;
    layout();
    for (c = _firstChild; c; c = c->_next) {
        c->layoutSubtree();
    }
}

void UIWidget::convertUnits(const UIStyleChange &change)
{
    UIWidget *child;
    _rect = change.units.rect(_rect);
    for (child = _firstChild; child; child = child->_next) {
        child->convertUnits(change);
    }
}

void UIWidget::setScrollBarsWhenNeeded(bool whenNeeded)
{
    UIWidget *child;
    for (child = _firstChild; child; child = child->_next) {
        child->setScrollBarsWhenNeeded(whenNeeded);
    }
}

const UITheme *UIWidget::childTheme(const UITheme *theme, const UILook *look)
{
    CORE_UNUSED(look);
    return theme;
}

void UIWidget::removeChild(UIWidget *child)
{
    UIScreen *s = screen();
    if (s) {
        child->invalidate();
        s->forgetSubtree(child);
    }
    unlink(child);
}

void UIWidget::raiseChild(UIWidget *child)
{
    CORE_ASSERT(child->_parent == this);
    if (child == _lastChild) {
        return;
    }
    unlink(child);
    linkLast(child);
    child->invalidate();
}

void UIWidget::lowerChild(UIWidget *child)
{
    CORE_ASSERT(child->_parent == this);
    if (child == _firstChild) {
        return;
    }
    unlink(child);
    child->_parent = this;
    child->_prev = NULL;
    child->_next = _firstChild;
    _firstChild->_prev = child;
    _firstChild = child;
    child->invalidate();
}

bool UIWidget::isAncestorOf(const UIWidget *w) const
{
    for (w = w ? w->_parent : NULL; w; w = w->_parent) {
        if (w == this) {
            return true;
        }
    }
    return false;
}

UIScreen *UIWidget::screen() const
{
    const UIWidget *w = this;
    while (w->_parent) {
        w = w->_parent;
    }
    return w->_screen;
}

const UILook *UIWidget::look() const
{
    UIScreen *s = screen();
    return s ? s->look() : NULL;
}

/* ---- Geometry ---------------------------------------------------------- */

void UIWidget::setRect(const UIRect &r)
{
    bool resized = r.w != _rect.w || r.h != _rect.h;
    if (r == _rect) {
        return;
    }
    invalidate();     /* the old area */
    _rect = r;
    invalidate();     /* the new area */
    if (resized) {
        layout();
    }
}

UIPoint UIWidget::screenOrigin() const
{
    UIPoint p(0, 0);
    const UIWidget *w;
    for (w = this; w; w = w->_parent) {
        p.x += w->_rect.x;
        p.y += w->_rect.y;
    }
    return p;
}

UIWidget *UIWidget::childAt(int x, int y) const
{
    UIWidget *c;
    for (c = _lastChild; c; c = c->_prev) {   /* topmost first */
        if (c->_visible && c->_rect.contains(x, y) &&
            c->containsPoint(x - c->_rect.x, y - c->_rect.y)) {
            return c;
        }
    }
    return NULL;
}

bool UIWidget::containsPoint(int x, int y) const
{
    return localRect().contains(x, y);
}

/* ---- State ------------------------------------------------------------- */

void UIWidget::setVisible(bool visible)
{
    UIScreen *s;
    if (visible == _visible) {
        return;
    }
    if (visible) {
        _visible = true;
        invalidate();
        return;
    }
    invalidate();
    _visible = false;
    s = screen();
    if (s) {
        s->forgetSubtree(this);
    }
}

bool UIWidget::visibleOnScreen() const
{
    const UIWidget *w;
    for (w = this; w; w = w->_parent) {
        if (!w->_visible) {
            return false;
        }
    }
    return true;
}

void UIWidget::setEnabled(bool enabled)
{
    UIScreen *s;
    if (enabled == _enabled) {
        return;
    }
    _enabled = enabled;
    invalidate();
    s = screen();
    if (!enabled && s) {
        s->forgetSubtree(this);
    }
}

bool UIWidget::effectivelyEnabled() const
{
    const UIWidget *w;
    for (w = this; w; w = w->_parent) {
        if (!w->_enabled) {
            return false;
        }
    }
    return true;
}

bool UIWidget::hasFocus() const
{
    UIScreen *s = screen();
    return s && s->focus() == this;
}

bool UIWidget::hovered() const
{
    UIScreen *s = screen();
    return s && s->hovered() == this;
}

bool UIWidget::setFocus()
{
    UIScreen *s = screen();
    return s && s->setFocus(this);
}

/* ---- Painting ---------------------------------------------------------- */

void UIWidget::invalidate()
{
    invalidateRect(localRect());
}

void UIWidget::invalidateRect(const UIRect &local)
{
    UIScreen *s = screen();
    const UIWidget *w;
    UIRect r;

    if (!s || !visibleOnScreen()) {
        return;
    }
    /* Clip through every ancestor: hidden parts need no repaint. */
    r = local.intersection(localRect());
    for (w = this; w->_parent; w = w->_parent) {
        r = r.translated(w->_rect.x, w->_rect.y).intersection(w->_parent->localRect());
    }
    s->damage(r.translated(w->_rect.x, w->_rect.y));
}

void UIWidget::paint(UIPaintContext &ctx)
{
    CORE_UNUSED(ctx);   /* a plain container paints nothing itself */
}

/* ---- Layout and events (defaults) -------------------------------------- */

void UIWidget::layout()
{
}

UISize UIWidget::preferredSize() const
{
    return size();
}

UIWidget *UIWidget::tooltipPopupAt(int x, int y, UITooltipContent *below, UIRect *area) const
{
    CORE_UNUSED(x);
    CORE_UNUSED(y);
    CORE_UNUSED(below);
    CORE_UNUSED(area);
    return NULL;
}

UISize UIWidget::minimumSize() const
{
    return preferredSize();
}

bool UIWidget::expanding(UIOrientation o) const
{
    CORE_UNUSED(o);
    return false;
}

void UIWidget::setTextSize(int columns, int lines)
{
    _textSize = UISize(CORE_MAX(columns, 0), CORE_MAX(lines, 0));
}

UISize UIWidget::textSize(const UISize &fallback) const
{
    return UISize(_textSize.w > 0 ? _textSize.w : fallback.w,
                  _textSize.h > 0 ? _textSize.h : fallback.h);
}

bool UIWidget::onKey(const UIKeyEvent &e)
{
    CORE_UNUSED(e);
    return false;
}

bool UIWidget::onKeyUp(const UIKeyEvent &e)
{
    CORE_UNUSED(e);
    return false;
}

bool UIWidget::onText(uint32_t codepoint, uint32_t modifiers)
{
    CORE_UNUSED(codepoint);
    CORE_UNUSED(modifiers);
    return false;
}

bool UIWidget::onMouse(const UIMouseEvent &e)
{
    CORE_UNUSED(e);
    return false;
}

void UIWidget::onFocusChanged(bool focused)
{
    CORE_UNUSED(focused);
    invalidate();   /* most widgets look different when focused */
}

void UIWidget::onFocusWithinChanged(bool inside)
{
    CORE_UNUSED(inside);
}

bool UIWidget::onNotify(const UINotification &n)
{
    CORE_UNUSED(n);
    return false;
}

bool UIWidget::notify(UINotifyKind kind, UICommandId command)
{
    UINotification n;
    UIScreen *s;
    UIWidget *w;

    n.source = this;
    n.kind = kind;
    n.command = command;
    for (w = _parent; w; w = w->_parent) {
        if (w->onNotify(n)) {
            return true;
        }
    }
    s = screen();
    return kind == UI_NOTIFY_COMMAND && s && s->commands() && s->commands()->execute(command);
}

/* ---- Hotkeys and default action --------------------------------------- */

uint32_t UIWidget::hotkey() const
{
    return 0;
}

bool UIWidget::isDefaultAction() const
{
    return false;
}

void UIWidget::activate()
{
    setFocus();
}

bool UIWidget::hasHotkey(uint32_t cp) const
{
    return hotkey() == cp;
}

void UIWidget::activateHotkey(uint32_t cp)
{
    CORE_UNUSED(cp);
    activate();
}

UIWidget *UIWidget::findInScope(Match match, const void *user)
{
    UIWidget *c;
    if (!_visible || !_enabled) {
        return NULL;
    }
    if (match(this, user)) {
        return this;
    }
    for (c = _firstChild; c; c = c->_next) {
        UIWidget *found = c->isFocusScope() ? NULL : c->findInScope(match, user);
        if (found) {
            return found;
        }
    }
    return NULL;
}

static bool matchesHotkey(const UIWidget *w, const void *user)
{
    return w->hasHotkey(*static_cast<const uint32_t *>(user));
}

static bool isDefault(const UIWidget *w, const void *user)
{
    CORE_UNUSED(user);
    return w->isDefaultAction();
}

UIWidget *UIWidget::findHotkey(uint32_t cp)
{
    return cp ? findInScope(matchesHotkey, &cp) : NULL;
}

UIWidget *UIWidget::findDefaultAction()
{
    return findInScope(isDefault, NULL);
}

/* ---- Focus commands, context menus, tooltips --------------------------- */

bool UIWidget::focusCommandState(UICommandId id, bool *enabled) const
{
    CORE_UNUSED(id);
    CORE_UNUSED(enabled);
    return false;
}

void UIWidget::runFocusCommand(UICommandId id)
{
    CORE_UNUSED(id);
}

bool UIWidget::onContextMenu(int x, int y, bool keyboard)
{
    CORE_UNUSED(x);
    CORE_UNUSED(y);
    CORE_UNUSED(keyboard);
    return false;
}

UIPoint UIWidget::contextMenuPoint() const
{
    return UIPoint(0, 1);
}

void UIWidget::refreshCommandState()
{
}

void UIWidget::setTooltip(const char *utf8)
{
    _tooltip.set(utf8);
}

bool UIWidget::tooltipAt(int x, int y, UIString *out, UIRect *area) const
{
    CORE_UNUSED(x);
    CORE_UNUSED(y);
    if (_tooltip.empty()) {
        return false;
    }
    *out = _tooltip;
    *area = localRect();
    return true;
}

bool UIWidget::tooltipContentAt(int x, int y, UITooltipContent *out, UIRect *area) const
{
    UIString text;
    if (!tooltipAt(x, y, &text, area)) {
        return false;
    }
    *out = UITooltipContent(text);
    return true;
}

PlatCursor UIWidget::cursorAt(int x, int y) const
{
    CORE_UNUSED(x);
    CORE_UNUSED(y);
    return PLAT_CURSOR_ARROW;
}

bool UIWidget::onDialog() const
{
    for (const UIWidget *w = this; w != NULL; w = w->parent()) {
        if (w->isDialogFace()) {
            return true;
        }
    }
    return false;
}
