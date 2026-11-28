#include "ui/widgets/UIStaticText.h"

#include "ui/UILook.h"

#include <limits.h>

UIStaticText::UIStaticText(const char *text) : _text(text), _wrapChars(-1)
{
}

void UIStaticText::setText(const char *text)
{
    _text.set(text);
    _wrapChars = -1;
    invalidate();
}

void UIStaticText::rewrap(const UILook &look)
{
    int chars = rect().w / look.charWidth();
    if (chars != _wrapChars) {
        _lines.wrap(_text.cStr(), _text.length(), chars);
        _wrapChars = chars;
    }
}

void UIStaticText::layout()
{
    const UILook *l = look();
    if (l) {
        rewrap(*l);
    }
}

int UIStaticText::heightForWidth(int width) const
{
    const UILook *l = look();
    UIWrappedText lines;

    CORE_ASSERT(l != NULL);
    lines.wrap(_text.cStr(), _text.length(), width / l->charWidth());
    return lines.lineCount() * l->lineHeight();
}

UISize UIStaticText::preferredSize() const
{
    const UILook *l = look();
    UIWrappedText lines;

    if (!l) {
        return size();
    }
    lines.wrap(_text.cStr(), _text.length(), textSize(UISize(INT_MAX, 0)).w);
    return UISize(lines.widest() * l->charWidth(), lines.lineCount() * l->lineHeight());
}

void UIStaticText::paint(UIPaintContext &ctx)
{
    int lh = ctx.look->lineHeight(), i;

    rewrap(*ctx.look);
    for (i = 0; i < _lines.lineCount() && i * lh < rect().h; i++) {
        UITextSpan span = _lines.line(i);
        UITextView view;
        view.text = _text.cStr() + span.offset;
        view.len = span.len;
        view.enabled = effectivelyEnabled();
        view.onDialog = onDialog();
        ctx.look->paintText(ctx, UIRect(0, i * lh, rect().w, lh), view);
    }
}
