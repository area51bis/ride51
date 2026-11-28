#include "ui/widgets/UITextInput.h"

#include "ui/UILook.h"
#include "ui/text/UITextColumns.h"

UITextInput::UITextInput(int maxChars) : UITextEdit(maxChars, false), _first(0)
{
}

UITextInput::~UITextInput()
{
}

int UITextInput::visibleChars() const
{
    const UILook *l = look();
    return l ? l->textInputTextRect(fieldRect()).w / l->charWidth() : 0;
}

int UITextInput::columns() const
{
    return uiTextColumns(buffer().line(0), editor().tabWidth());
}

void UITextInput::scrollToCursor()
{
    int w = visibleChars(), column = cursorColumn();
    if (w <= 0) {
        return;
    }
    if (column < _first) {
        _first = column;
    } else if (column >= _first + w) {
        _first = column - w + 1;
    }
    /* No empty room at the right while there is hidden text at the left. */
    _first = CORE_MAX(CORE_MIN(_first, columns() - w + 1), 0);
}

UITextPos UITextInput::positionAt(int x, int y) const
{
    const UILook *l = look();
    UIRect r;
    CORE_UNUSED(y);
    if (!l) {
        return uiTextPos(0, 0);
    }
    r = l->textInputTextRect(fieldRect());
    if (x < r.x) {
        return editor().atColumn(0, CORE_MAX(_first - 1, 0));   /* left of the text: scroll back */
    }
    return editor().atColumn(0, _first + (x - r.x) / l->charWidth());
}

void UITextInput::paint(UIPaintContext &ctx)
{
    UITextInputView v;
    CoreStr line = buffer().line(0);
    v.text = line.ptr;
    v.len = line.len;
    v.first = _first;
    v.cursor = cursorColumn();
    v.selBegin = editor().column(selectionBegin());
    v.selEnd = editor().column(selectionEnd());
    v.state = UILook::controlState(*this, false);
    v.arrowAfter = fieldRect().right() < localRect().right();   /* a combo's arrow */
    ctx.look->paintTextInput(ctx, fieldRect(), v);
}

UIRect UITextInput::fieldRect() const
{
    return localRect();
}

void UITextInput::layout()
{
    scrollToCursor();
}

void UITextInput::onFocusChanged(bool focused)
{
    if (focused) {
        selectAll();
    }
    UITextEdit::onFocusChanged(focused);
}

UIPoint UITextInput::contextMenuPoint() const
{
    const UILook *l = look();
    UIRect r;
    if (!l) {
        return UIWidget::contextMenuPoint();
    }
    r = l->textInputTextRect(fieldRect());
    return UIPoint(r.x + (cursorColumn() - _first) * l->charWidth(), r.bottom());
}

/* A few characters, as high as it is. */
UISize UITextInput::minimumSize() const
{
    const UILook *l = look();
    UISize want = preferredSize();
    if (!l) {
        return want;
    }
    return UISize(CORE_MIN(l->outerSize(&UILook::textInputTextRect,
                                        UISize(MIN_CHARS * l->charWidth(), 0)).w, want.w),
                  want.h);
}

UISize UITextInput::preferredSize() const
{
    const UILook *l = look();
    if (!l) {
        return size();
    }
    return UISize(l->outerSize(&UILook::textInputTextRect,
                               UISize(textSize(UISize(20, 1)).w * l->charWidth(), 0)).w,
                  l->fieldHeight());
}
