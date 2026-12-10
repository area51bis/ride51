#include "ui/widgets/UIRichTextView.h"

#include "ui/UILook.h"

#include <string.h>

enum { ACROSS_STEP = 4 };   /* characters Left and Right scroll */

UIRichTextView::UIRichTextView()
    : _columns(0), _widest(0), _pinnedLines(0), _chosen(-1), _followed(-1),
      _bar(new UIScrollBar(UI_VERTICAL)), _hbar(new UIScrollBar(UI_HORIZONTAL)),
      _scroll(this, this), _across(this, this)
{
    core_array_init(&_chars, sizeof(uint32_t));
    core_array_init(&_roles, sizeof(UIRole));
    core_array_init(&_linkOf, sizeof(int));
    core_array_init(&_lines, sizeof(Line));
    core_array_init(&_links, sizeof(Link));
    setFocusable(true);
    _bar->setBackground(UI_ROLE_EDITOR_BG);
    _hbar->setBackground(UI_ROLE_EDITOR_BG);
    _hbar->setVisible(false);
    addChild(_bar);
    addChild(_hbar);
}

UIRichTextView::~UIRichTextView()
{
    core_array_fini(&_chars);
    core_array_fini(&_roles);
    core_array_fini(&_linkOf);
    core_array_fini(&_lines);
    core_array_fini(&_links);
}

/* ---- Geometry ------------------------------------------------------------ */

int UIRichTextView::lineHeight() const
{
    const UILook *l = look();
    return l ? l->lineHeight() : 1;
}

/* The text: all of it but the bars, while they are shown. */
UIRect UIRichTextView::textRect() const
{
    const UILook *l = look();
    int           t = l ? l->scrollBarThickness() : 1;
    int           bar = _bar->visible() ? t : 0, hbar = _hbar->visible() ? t : 0;
    UIRect        r = localRect();
    return UIRect(r.x, r.y, CORE_MAX(r.w - bar, 0), CORE_MAX(r.h - hbar, 0));
}

UIRect UIRichTextView::bodyRect() const
{
    UIRect r = textRect();
    int    top = CORE_MIN(_pinnedLines * lineHeight(), r.h);
    return UIRect(r.x, r.y + top, r.w, r.h - top);
}

int UIRichTextView::charWidth() const
{
    const UILook *l = look();
    return l ? l->charWidth() : 1;
}

int UIRichTextView::columnsShown() const
{
    return CORE_MAX(textRect().w / charWidth(), 1);
}

int UIRichTextView::topLine() const
{
    return _pinnedLines + _scroll.position() / lineHeight();
}

int UIRichTextView::visibleLines() const
{
    return CORE_MAX(bodyRect().h / lineHeight(), 1);
}

/* ---- Layout -------------------------------------------------------------- */

void UIRichTextView::addLine(int indent, const uint32_t *cps, const UIRole *roles,
                             const int *links, int count, bool code)
{
    Line   line;
    UIRole fg = UI_ROLE_EDITOR_FG;
    int    none = -1;
    uint32_t space = ' ';
    line.first = _chars.count;
    line.len = indent + count;
    line.code = code;
    _widest = CORE_MAX(_widest, line.len);
    for (int i = 0; i < indent; i++) {
        core_array_append(&_chars, &space);
        core_array_append(&_roles, &fg);
        core_array_append(&_linkOf, &none);
    }
    for (int i = 0; i < count; i++) {
        core_array_append(&_chars, &cps[i]);
        core_array_append(&_roles, &roles[i]);
        core_array_append(&_linkOf, &links[i]);
        if (links[i] >= 0 && CORE_ARRAY_AT(&_links, Link, (size_t)links[i])->line < 0) {
            CORE_ARRAY_AT(&_links, Link, (size_t)links[i])->line = (int)_lines.count;
        }
    }
    core_array_append(&_lines, &line);
}

/* Block `block`'s characters (in `cps`, `roles`, `links`: scratch) as lines of `width`
 * characters: a paragraph broken at the last space that fits (a word longer than the width
 * cut); code one line, whatever its width. */
void UIRichTextView::layBlock(int block, int width, CoreArray *cps, CoreArray *roles,
                              CoreArray *links)
{
    const UIRichText::Block &b = _text.block(block);
    int                      prevTarget = -1;
    core_array_clear(cps);
    core_array_clear(roles);
    core_array_clear(links);
    for (int s = 0; s < b.spanCount; s++) {
        const UIRichText::Span &sp = _text.span(b.firstSpan + s);
        const char             *t = _text.text();
        int                     link = -1;
        if (sp.target >= 0) {
            if (sp.target != prevTarget) {
                Link k = { sp.target, -1 };
                core_array_append(&_links, &k);
            }
            link = (int)_links.count - 1;
        }
        prevTarget = sp.target;
        for (size_t at = sp.begin; at < sp.end;) {
            uint32_t cp;
            size_t   n = core_utf8_decode(t + at, sp.end - at, &cp);
            at += n > 0 ? n : 1;
            core_array_append(cps, &cp);
            core_array_append(roles, &sp.role);
            core_array_append(links, &link);
        }
    }
    int       count = (int)cps->count, s = 0, indent = b.indent + (b.bullet ? 2 : 0);
    int       w = b.code ? CORE_MAX(count, 1) : CORE_MAX(width - indent, 1);
    size_t    first = _lines.count;
    const uint32_t *c = CORE_ARRAY_DATA(cps, uint32_t);
    if (count == 0) {
        addLine(0, c, NULL, NULL, 0, b.code);
        return;
    }
    while (s < count) {
        int end = CORE_MIN(s + w, count), next = end;
        if (!b.code && end < count) {
            int p = end;
            while (p > s && c[p] != ' ') {
                p--;
            }
            if (p > s) {
                end = p;
                next = p + 1;
            }
        }
        addLine(indent, c + s, CORE_ARRAY_DATA(roles, UIRole) + s,
                CORE_ARRAY_DATA(links, int) + s, end - s, b.code);
        s = next;
    }
    if (b.bullet && _lines.count > first) {   /* "• " before its first line */
        const Line &l = *CORE_ARRAY_AT(&_lines, Line, first);
        if (l.len > b.indent) {
            *CORE_ARRAY_AT(&_chars, uint32_t, l.first + (size_t)b.indent) = 0x2022;
        }
    }
}

void UIRichTextView::relayout()
{
    CoreArray cps, roles, links;
    _columns = columnsShown();
    _widest = 0;
    _pinnedLines = 0;
    core_array_clear(&_chars);
    core_array_clear(&_roles);
    core_array_clear(&_linkOf);
    core_array_clear(&_lines);
    core_array_clear(&_links);
    core_array_init(&cps, sizeof(uint32_t));
    core_array_init(&roles, sizeof(UIRole));
    core_array_init(&links, sizeof(int));
    for (int i = 0; i < _text.blockCount(); i++) {
        layBlock(i, _columns, &cps, &roles, &links);
        if (i + 1 == _text.pinnedBlocks()) {
            _pinnedLines = lineCount();
        }
    }
    core_array_fini(&cps);
    core_array_fini(&roles);
    core_array_fini(&links);
    if (_chosen >= linkCount()) {
        _chosen = -1;
    }
}

void UIRichTextView::textChanged()
{
    _chosen = -1;
    _followed = -1;
    relayout();
    syncBar();
    _scroll.jumpTo(0);
    _across.jumpTo(0);
    invalidate();
}

/* Each bar only while its way does not fit: the vertical one while the lines do not (the text
 * laid out again when that changes its width), the horizontal one while a line of code does
 * not; each takes room from the other. */
void UIRichTextView::syncBar()
{
    const UILook *l = look();
    int           t = l ? l->scrollBarThickness() : 1, h = lineHeight(), cw = charWidth();
    UIRect        r = localRect();
    for (int pass = 0; pass < 2; pass++) {   /* one bar may bring the other */
        _hbar->setVisible(_widest * cw > textRect().w);
        bool down = (lineCount() - _pinnedLines) * h > bodyRect().h;
        if (down != _bar->visible()) {
            _bar->setVisible(down);
            relayout();
        }
    }
    UIRect text = textRect(), body = bodyRect();
    _bar->setRect(UIRect(r.right() - t, body.y, t, body.h));
    _hbar->setRect(UIRect(r.x, r.bottom() - t, text.w, t));
    _scroll.setMaximum((lineCount() - _pinnedLines) * h - body.h);
    _bar->setRange(0, _scroll.maximum(), CORE_MAX(body.h, 1));
    _bar->setStep(h);
    _bar->setValue(_scroll.position());
    _across.setMaximum(_widest * cw - text.w);
    _hbar->setRange(0, _across.maximum(), CORE_MAX(text.w, 1));
    _hbar->setStep(cw);
    _hbar->setValue(_across.position());
}

void UIRichTextView::layout()
{
    if (columnsShown() != _columns) {
        relayout();
    }
    syncBar();
    if (_chosen >= 0) {
        reveal(linkLine(_chosen));
    }
}

void UIRichTextView::scrollerMoved(UIScroller &scroller)
{
    (&scroller == &_scroll ? _bar : _hbar)->setValue(scroller.position());
    invalidate();
}

void UIRichTextView::convertUnits(const UIStyleChange &change)
{
    int max = change.units.y(_scroll.maximum()), pos = change.units.y(_scroll.position());
    int maxX = change.units.x(_across.maximum()), posX = change.units.x(_across.position());
    UIWidget::convertUnits(change);
    _scroll.setMaximum(max);
    _scroll.jumpTo(pos);
    _across.setMaximum(maxX);
    _across.jumpTo(posX);
}

/* Brings `line` into view, from where the view is going (a pinned one always is). */
void UIRichTextView::reveal(int line)
{
    int h = lineHeight(), view = bodyRect().h, at = _scroll.target(), to = at;
    line -= _pinnedLines;
    if (line < 0 || view <= 0) {
        return;
    }
    if (line * h < at) {
        to = line * h;
    } else if ((line + 1) * h > at + view) {
        to = (line + 1) * h - view;
    }
    _scroll.glideTo(to);
}

/* ---- Lines and links ---------------------------------------------------- */

void UIRichTextView::lineText(int line, UIString *out) const
{
    CoreStrBuf  buf;
    const Line &l = *CORE_ARRAY_AT(&_lines, Line, (size_t)line);
    core_strbuf_init(&buf);
    for (int i = 0; i < l.len; i++) {
        core_strbuf_append_codepoint(&buf, *CORE_ARRAY_AT(&_chars, uint32_t, l.first + i));
    }
    out->set(buf.data != NULL ? buf.data : "", buf.len);
    core_strbuf_fini(&buf);
}

int UIRichTextView::linkTarget(int link) const
{
    return CORE_ARRAY_AT(&_links, Link, (size_t)link)->target;
}

int UIRichTextView::linkLine(int link) const
{
    return CORE_ARRAY_AT(&_links, Link, (size_t)link)->line;
}

void UIRichTextView::chooseLink(int link)
{
    if (link < -1 || link >= linkCount()) {
        return;
    }
    _chosen = link;
    if (link >= 0) {
        reveal(linkLine(link));
    }
    invalidate();
}

void UIRichTextView::follow(int link)
{
    if (link < 0 || link >= linkCount()) {
        return;
    }
    chooseLink(link);
    _followed = linkTarget(link);
    notify(UI_NOTIFY_ACTIVATED);
}

int UIRichTextView::linkAt(int x, int y) const
{
    const UILook *l = look();
    UIRect        r = textRect(), body = bodyRect();
    int           line, column;
    if (!r.contains(x, y)) {
        return -1;
    }
    if (y < body.y) {   /* a pinned line: not scrolled */
        line = (y - r.y) / lineHeight();
        column = (x - r.x) / (l ? l->charWidth() : 1);
    } else {
        line = _pinnedLines + (y - body.y + _scroll.position()) / lineHeight();
        column = (x - r.x + _across.position()) / (l ? l->charWidth() : 1);
    }
    if (line >= lineCount()) {
        return -1;
    }
    const Line &ln = *CORE_ARRAY_AT(&_lines, Line, (size_t)line);
    return column < ln.len ? *CORE_ARRAY_AT(&_linkOf, int, ln.first + (size_t)column) : -1;
}

/* ---- Painting ------------------------------------------------------------ */

void UIRichTextView::paint(UIPaintContext &ctx)
{
    UIRect text = textRect(), body = bodyRect();
    int    h = ctx.look->lineHeight(), pos = _scroll.position();
    int    left = _across.position();
    int    w = CORE_MAX(text.w + left, _widest * ctx.look->charWidth());   /* code's bg across */

    ctx.painter->pushFrame(UIRect(text.x, text.y, text.w, body.y - text.y));
    for (int i = 0; i < _pinnedLines; i++) {
        paintLine(ctx, i, UIRect(0, i * h, text.w, h));
    }
    ctx.painter->popFrame();
    ctx.painter->pushFrame(body);
    for (int i = _pinnedLines + pos / h, y = (i - _pinnedLines) * h - pos; y < body.h;
         i++, y += h) {
        paintLine(ctx, i, UIRect(-left, y, w, h));
    }
    ctx.painter->popFrame();
}

/* Line `i` (or an empty one past the last) at `r`, in the current frame's coordinates. */
void UIRichTextView::paintLine(UIPaintContext &ctx, int i, const UIRect &r)
{
    UIControlState state = UILook::controlState(*this, false);
    {
        UITextLineView v;
        int            chosen[2];
        memset(&v, 0, sizeof(v));
        v.fg = UI_ROLE_EDITOR_FG;
        v.bg = UI_ROLE_EDITOR_BG;
        v.selFg = UI_ROLE_EDITOR_SELECTED_FG;
        v.selBg = UI_ROLE_EDITOR_SELECTED_BG;
        v.margin = -1;
        v.state = state;
        v.state.focused = false;   /* no cursor */
        if (i < lineCount()) {
            const Line &ln = *CORE_ARRAY_AT(&_lines, Line, (size_t)i);
            const int  *links = CORE_ARRAY_AT(&_linkOf, int, ln.first);
            v.chars = CORE_ARRAY_AT(&_chars, uint32_t, ln.first);
            v.colors = CORE_ARRAY_AT(&_roles, UIRole, ln.first);
            v.len = ln.len;
            v.bg = ln.code ? UI_ROLE_HELP_CODE_BG : UI_ROLE_EDITOR_BG;
            if (_chosen >= 0) {   /* the chosen link's part of the line */
                int a = 0;
                while (a < ln.len && links[a] != _chosen) {
                    a++;
                }
                int b = a;
                while (b < ln.len && links[b] == _chosen) {
                    b++;
                }
                if (a < b) {
                    chosen[0] = a, chosen[1] = b;
                    v.selections = chosen;
                    v.selectionCount = 1;
                }
            }
        }
        ctx.look->paintTextLine(ctx, r, v);
    }
}

/* ---- Events -------------------------------------------------------------- */

bool UIRichTextView::onNotify(const UINotification &n)
{
    if (n.source == _bar && n.kind == UI_NOTIFY_CHANGED) {
        _scroll.jumpTo(_bar->value());
        return true;
    }
    if (n.source == _hbar && n.kind == UI_NOTIFY_CHANGED) {
        _across.jumpTo(_hbar->value());
        return true;
    }
    return false;
}

bool UIRichTextView::onKey(const UIKeyEvent &e)
{
    int  h = lineHeight(), page = (visibleLines() - 1) * h;
    bool shift = (e.modifiers & PLAT_MOD_SHIFT) != 0;
    if (e.modifiers & (PLAT_MOD_ALT | PLAT_MOD_CTRL)) {
        return false;
    }
    if (e.scancode == PLAT_SCANCODE_TAB) {
        int n = linkCount();
        if (n > 0) {
            chooseLink(_chosen < 0 ? (shift ? n - 1 : 0) : (_chosen + (shift ? n - 1 : 1)) % n);
        }
        return true;
    }
    if (shift) {
        return false;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_UP: _scroll.glideBy(-h); return true;
    case PLAT_SCANCODE_DOWN: _scroll.glideBy(h); return true;
    case PLAT_SCANCODE_LEFT: _across.glideBy(-ACROSS_STEP * charWidth()); return true;
    case PLAT_SCANCODE_RIGHT: _across.glideBy(ACROSS_STEP * charWidth()); return true;
    case PLAT_SCANCODE_PAGEUP: _scroll.glideBy(-CORE_MAX(page, h)); return true;
    case PLAT_SCANCODE_PAGEDOWN: _scroll.glideBy(CORE_MAX(page, h)); return true;
    case PLAT_SCANCODE_HOME: _scroll.glideTo(0); return true;
    case PLAT_SCANCODE_END: _scroll.glideTo(_scroll.maximum()); return true;
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER:
        if (_chosen >= 0) {
            follow(_chosen);
            return true;
        }
        return false;
    default: return false;
    }
}

bool UIRichTextView::onMouse(const UIMouseEvent &e)
{
    switch (e.kind) {
    case UI_MOUSE_DOWN:
        if (e.button == PLAT_MOUSE_LEFT && textRect().contains(e.x, e.y)) {
            int link = linkAt(e.x, e.y);
            if (link >= 0) {
                follow(link);
            }
            return true;
        }
        return false;
    case UI_MOUSE_WHEEL:
        if (e.modifiers & PLAT_MOD_SHIFT) {
            _across.glideBy(UIScrollBar::wheelDelta(e.wheelDy) * charWidth());
        } else {
            _scroll.glideBy(UIScrollBar::wheelDelta(e.wheelDy) * lineHeight());
            _across.glideBy(UIScrollBar::wheelDeltaAcross(e.wheelDx) * charWidth());
        }
        return true;
    default: return false;
    }
}

PlatCursor UIRichTextView::cursorAt(int x, int y) const
{
    return linkAt(x, y) >= 0 ? PLAT_CURSOR_HAND : UIWidget::cursorAt(x, y);
}

UISize UIRichTextView::preferredSize() const
{
    const UILook *l = look();
    UISize        text = textSize(UISize(40, 12));
    if (!l) {
        return size();
    }
    return UISize(text.w * l->charWidth() + l->scrollBarThickness(), text.h * l->lineHeight());
}

UISize UIRichTextView::minimumSize() const
{
    const UILook *l = look();
    if (!l) {
        return preferredSize();
    }
    return UISize(12 * l->charWidth() + l->scrollBarThickness(), 3 * l->lineHeight());
}

bool UIRichTextView::expanding(UIOrientation o) const
{
    CORE_UNUSED(o);
    return true;
}
