#include "ui/widgets/UIInlineEdit.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"

/* Enter keeps it, Esc and the focus going leave it. */
class UIInlineEdit::Input : public UITextInput {
public:
    explicit Input(UIInlineEdit *edit) : _edit(edit) {}

    virtual bool onKey(const UIKeyEvent &e)
    {
        if (e.modifiers == 0 && (e.scancode == PLAT_SCANCODE_RETURN ||
                                 e.scancode == PLAT_SCANCODE_KP_ENTER)) {
            _edit->close(true);
            return true;
        }
        if (e.modifiers == 0 && e.scancode == PLAT_SCANCODE_ESCAPE) {
            _edit->close(false);
            return true;
        }
        return UITextInput::onKey(e);
    }
    virtual void onFocusChanged(bool focused)
    {
        UITextInput::onFocusChanged(focused);
        if (!focused) {
            _edit->close(false);
        }
    }

private:
    UIInlineEdit *_edit;
};

UIInlineEdit::UIInlineEdit() : _input(NULL), _host(NULL), _listener(NULL)
{
}

UIInlineEdit::~UIInlineEdit()
{
    cancel();
}

bool UIInlineEdit::open(UIWidget *host, int textX, int y, int right, const char *text,
                        Listener *listener)
{
    const UILook *l = host->look();
    cancel();
    if (l == NULL) {
        return false;
    }
    int    h = l->lineHeight();
    UIRect local = host->localRect();
    int    x = textX - l->textInputTextRect(UIRect(0, 0, right - textX, h)).x;   /* its text
                                                                                 * there */
    if (y < local.y || y + h > local.bottom() || textX >= right || x < local.x) {
        return false;
    }
    _host = host;
    _listener = listener;
    _input = new Input(this);
    host->addChild(_input);
    _input->setRect(UIRect(x, y, right - x, h));
    _input->setText(text);
    _input->selectAll();
    _input->setFocus();
    host->invalidate();
    return true;
}

UITextInput *UIInlineEdit::input() const
{
    return _input;
}

/* Ends it; with `commit`, its text goes to the listener once the input is gone. */
void UIInlineEdit::close(bool commit)
{
    Input    *in = _input;
    UIWidget *host = _host;
    if (in == NULL) {
        return;
    }
    _input = NULL;
    UIString  text(in->text());
    Listener *listener = _listener;
    UIScreen *s = host->screen();
    if (in->hasFocus()) {
        host->setFocus();   /* (not its losing it again: _input is NULL) */
    }
    host->removeChild(in);
    if (s != NULL) {
        s->destroyLater(in);
    } else {
        delete in;
    }
    host->invalidate();
    if (commit && listener != NULL) {
        listener->inlineEdited(text.cStr());
    }
}
