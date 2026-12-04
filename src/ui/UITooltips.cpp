#include "ui/UITooltips.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"

UITooltipWidget::UITooltipWidget(const UITooltipContent &content) : _content(content)
{
}

void UITooltipWidget::setContent(const UITooltipContent &content)
{
    if (!content.equals(_content)) {
        _content = content;
        invalidate();
    }
}

UISize UITooltipWidget::boxSize() const
{
    const UILook *l = look();
    return l ? l->tooltipSize(_content.view()) : UISize(0, 0);
}

UIRect UITooltipWidget::box() const
{
    const UILook *l = look();
    UISize        shadow = l ? l->shadowSize() : UISize(0, 0);
    return UIRect(0, 0, CORE_MAX(rect().w - shadow.w, 0), CORE_MAX(rect().h - shadow.h, 0));
}

void UITooltipWidget::placeBox(int x, int y)
{
    const UILook *l = look();
    UISize        size = boxSize(), shadow = l ? l->shadowSize() : UISize(0, 0);
    setRect(UIRect(x, y, size.w + shadow.w, size.h + shadow.h));
}

bool UITooltipWidget::containsPoint(int x, int y) const
{
    CORE_UNUSED(x);
    CORE_UNUSED(y);
    return false;
}

void UITooltipWidget::paint(UIPaintContext &ctx)
{
    ctx.look->paintShadow(ctx, box());
    ctx.look->paintTooltip(ctx, box(), _content.view());
}

static bool within(const UIWidget *a, const UIWidget *w)
{
    return a && w && (a == w || a->isAncestorOf(w));
}

UITooltipFrame::UITooltipFrame(UIWidget *inspector, const UITooltipContent &content)
    : _inspector(inspector), _content(content)
{
    addChild(inspector);
}

UISize UITooltipFrame::padding() const
{
    const UILook *l = look();
    UITooltipContent none;
    UISize           s = l ? l->tooltipSize(none.view()) : UISize(0, 0);
    return UISize(s.w / 2, l ? CORE_MAX(s.h - l->lineHeight(), 0) / 2 : 0);
}

UISize UITooltipFrame::boxSize() const
{
    const UILook *l = look();
    UISize        pad = padding(), in = _inspector->preferredSize(), doc(0, 0);
    if (l && !_content.empty()) {
        doc = l->tooltipSize(_content.view());
    }
    return UISize(CORE_MAX(in.w + 2 * pad.w, doc.w), in.h + 2 * pad.h + doc.h);
}

UIRect UITooltipFrame::box() const
{
    const UILook *l = look();
    UISize        shadow = l ? l->shadowSize() : UISize(0, 0);
    return UIRect(0, 0, CORE_MAX(rect().w - shadow.w, 0), CORE_MAX(rect().h - shadow.h, 0));
}

void UITooltipFrame::placeBox(int x, int y)
{
    const UILook *l = look();
    UISize        size = boxSize(), shadow = l ? l->shadowSize() : UISize(0, 0);
    setRect(UIRect(x, y, size.w + shadow.w, size.h + shadow.h));
}

bool UITooltipFrame::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_RESIZED && parent() != NULL) {
        UISize size = boxSize();
        int    x = CORE_MIN(rect().x, CORE_MAX(parent()->rect().w - size.w, 0));
        placeBox(x, rect().y);
        return true;
    }
    return UIWidget::onNotify(n);
}

void UITooltipFrame::layout()
{
    UISize pad = padding(), in = _inspector->preferredSize();
    UIRect b = box();
    _inspector->setRect(UIRect(pad.w, pad.h, CORE_MAX(b.w - 2 * pad.w, 0),
                               CORE_MIN(in.h, CORE_MAX(b.h - 2 * pad.h, 0))));
}

void UITooltipFrame::paint(UIPaintContext &ctx)
{
    UITooltipContent none;
    UIRect           b = box();
    int              doc = _inspector->rect().bottom() + padding().h;
    ctx.look->paintShadow(ctx, b);
    ctx.look->paintTooltip(ctx, b, none.view());
    if (!_content.empty() && doc < b.bottom()) {
        ctx.look->paintTooltip(ctx, UIRect(b.x, doc, b.w, b.bottom() - doc), _content.view());
    }
}

UITooltips::UITooltips(UIScreen *screen)
    : _screen(screen), _timer(this), _tip(NULL), _frame(NULL), _source(NULL), _hidden(NULL),
      _under(NULL)
{
}

bool UITooltips::holds(const UIWidget *w) const
{
    return within(_frame, w);
}

UITooltips::~UITooltips()
{
    _timer.stop();
}

UIRect UITooltips::bounds() const
{
    return _tip     ? _tip->box().translated(_tip->rect().x, _tip->rect().y)
         : _frame ? _frame->box().translated(_frame->rect().x, _frame->rect().y)
                  : UIRect();
}

void UITooltips::pointerMoved(UIWidget *w, int x, int y)
{
    if ((_tip || _frame) && w && within(_source, w) && _area.contains(x, y)) {
        return;   /* still on the part the tooltip belongs to */
    }
    if (_frame && within(_frame, w)) {
        return;   /* inside the one it can go into */
    }
    hide();
    _under = w;
    _pointer = UIPoint(x, y);
    if (w) {
        _timer.start(_screen->loop(), DELAY_MS, false);
    }
}

void UITooltips::hide()
{
    UIWidget *shown = _tip != NULL ? static_cast<UIWidget *>(_tip) : _frame;
    _hidden = shown ? _source : NULL;
    _timer.stop();
    _tip = NULL;
    _frame = NULL;
    if (shown) {
        _source = NULL;
        if (shown->parent()) {
            shown->parent()->removeChild(shown);
        }
        _screen->destroyLater(shown);   /* (a click inside it may be what hides it) */
    }
}

void UITooltips::forget(UIWidget *w)
{
    if (within(w, _tip) || within(w, _frame)) {
        _tip = NULL;   /* deleted with `w` */
        _frame = NULL;
        _source = NULL;
    }
    if (within(w, _source)) {
        hide();
    }
    if (within(w, _hidden)) {
        _hidden = NULL;
    }
    if (within(w, _under)) {
        _under = NULL;
        _timer.stop();
    }
}

void UITooltips::onTimer(UITimer &timer)
{
    CORE_UNUSED(timer);
    show();
}

void UITooltips::show()
{
    UITooltipContent content;
    UIRect           area;
    UIWidget        *w;

    if (_tip || _frame) {
        return;
    }
    for (w = _under; w; w = w->parent()) {   /* one to go into first */
        UIPoint   o = w->screenOrigin();
        UIWidget *inspector = w->tooltipPopupAt(_pointer.x - o.x, _pointer.y - o.y, &content,
                                                &area);
        if (inspector != NULL) {
            presentFrame(w, area.translated(o.x, o.y), inspector, content);
            return;
        }
    }
    content.clear();
    for (w = _under; w; w = w->parent()) {
        UIPoint o = w->screenOrigin();
        if (w->tooltipContentAt(_pointer.x - o.x, _pointer.y - o.y, &content, &area) &&
            !content.empty()) {
            break;
        }
    }
    if (w) {
        present(w, area.translated(w->screenOrigin().x, w->screenOrigin().y), _pointer, content);
    }
}

void UITooltips::showContent(UIWidget *source, const UIRect &area, UIPoint at,
                             const UITooltipContent &content)
{
    hide();
    if (!content.empty()) {
        present(source, area, at, content);
    }
}

/* The tooltip of `source` for its part `area` (screen units), one line
 * below `at`, or above it when there is no room. */
void UITooltips::present(UIWidget *source, const UIRect &area, UIPoint at,
                         const UITooltipContent &content)
{
    UIWidget     *root = _screen->root();
    const UILook *l = _screen->look();
    UISize        size;
    int           x, y;

    if (!root || !l) {
        return;
    }
    size = l->tooltipSize(content.view());
    size.w = CORE_MIN(size.w, root->rect().w);
    x = CORE_MAX(CORE_MIN(at.x, root->rect().w - size.w), 0);
    y = at.y + l->lineHeight();
    if (y + size.h > root->rect().h) {
        y = CORE_MAX(at.y - size.h, 0);
    }
    _source = source;
    _area = area;
    _content = content;
    _tip = new UITooltipWidget(content);
    root->addChild(_tip);
    _tip->placeBox(x, y);
}

/* The tooltip `source` gives for its part `area` (screen units) to go into: right below the
 * part, touching it (the pointer gets in without leaving both), or above it without room. */
void UITooltips::presentFrame(UIWidget *source, const UIRect &area, UIWidget *inspector,
                              const UITooltipContent &below)
{
    UIWidget     *root = _screen->root();
    UISize        size;
    int           x, y;
    if (!root) {
        delete inspector;
        return;
    }
    _frame = new UITooltipFrame(inspector, below);
    root->addChild(_frame);
    size = _frame->boxSize();
    size.w = CORE_MIN(size.w, root->rect().w);
    x = CORE_MAX(CORE_MIN(area.x, root->rect().w - size.w), 0);
    y = area.bottom();
    if (y + size.h > root->rect().h) {
        y = CORE_MAX(area.y - size.h, 0);
    }
    _source = source;
    _area = area;
    _frame->placeBox(x, y);
}
