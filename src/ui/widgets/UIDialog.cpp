#include "ui/widgets/UIDialog.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"
#include "ui/widgets/UIButton.h"

/* ---- Content: margins, body and button row ------------------------------ */

/* The button row is a grid of one row: left buttons from column 0, a
 * spring, right buttons after it. */
enum { BUTTON_SPRING = 64 };

class UIDialogContent : public UIWidget {
public:
    UIDialogContent()
        : _body(new UIBox(UI_VERTICAL, UI_SPACING_GROUP)), _buttons(new UIGrid()), _left(0),
          _right(0)
    {
        addChild(_body);
        addChild(_buttons);
        _buttons->setColumnStretch(BUTTON_SPRING, 1);
        _buttons->setUniform(UI_HORIZONTAL, true);
    }

    UIBox *body() const { return _body; }

    UIButton *addButton(UIButton *b, bool left)
    {
        CORE_ASSERT(_left < BUTTON_SPRING);
        _buttons->add(b, 0, left ? _left++ : BUTTON_SPRING + 1 + _right++, 1, 1, UI_ALIGN_FILL);
        layout();
        return b;
    }

    virtual UISize preferredSize() const { return around(_body->preferredSize()); }
    virtual UISize minimumSize() const { return around(_body->minimumSize()); }

    /* With the buttons and the margins around `body`. */
    UISize around(UISize body) const
    {
        const UILook *l = look();
        int h = body.h, w = body.w;
        UIInsets m;
        if (!l) {
            return size();
        }
        m = l->dialogMargins();
        if (hasButtons()) {
            UISize row = _buttons->preferredSize();
            w = CORE_MAX(w, row.w);
            h += l->spacing(UI_SPACING_GROUP).h + row.h;
        }
        return UISize(m.left + w + m.right, m.top + h + m.bottom);
    }

    virtual void layout()
    {
        const UILook *l = look();
        UIRect in;
        if (!l) {
            return;
        }
        in = localRect().inset(l->dialogMargins());
        _buttons->setVisible(hasButtons());
        if (hasButtons()) {
            int rowH = _buttons->preferredSize().h;
            int bodyH = CORE_MAX(in.h - rowH - l->spacing(UI_SPACING_GROUP).h, 0);
            _buttons->setRect(UIRect(in.x, in.bottom() - rowH, in.w, rowH));
            _body->setRect(UIRect(in.x, in.y, in.w, bodyH));
        } else {
            _body->setRect(in);
        }
    }

private:
    UIBox  *_body;
    UIGrid *_buttons;
    int     _left, _right;   /* buttons at each end */

    bool hasButtons() const { return _left + _right > 0; }
};

/* ---- Dialog ------------------------------------------------------------- */

UIDialog::UIDialog(const char *title)
    : UIWindow(title), _layout(new UIDialogContent()), _initialFocus(NULL), _over(NULL),
      _result(UI_COMMAND_CANCEL),
      _running(false), _done(false)
{
    setKind(UI_FRAME_DIALOG);
    setContent(_layout);
}

UIDialog::~UIDialog()
{
    CORE_ASSERT(!_running && _over == NULL);
}

UIBox *UIDialog::body() const
{
    return _layout->body();
}

UIWidget *UIDialog::add(UIWidget *part, int stretch, UIAlign align)
{
    return body()->add(part, stretch, align);
}

UIButton *UIDialog::addButton(UIButton *button)
{
    return _layout->addButton(button, false);
}

UIButton *UIDialog::addLeftButton(UIButton *button)
{
    return _layout->addButton(button, true);
}

void UIDialog::fitToContent()
{
    const UILook *l = look();
    UISize root, f;
    if (parent() == NULL || l == NULL) {
        return;
    }
    root = parent()->size();
    f = l->frameSize(_layout->preferredSize());
    setFrameRect(UIRect(frameRect().x, frameRect().y, CORE_MIN(f.w, root.w),
                        CORE_MIN(f.h, root.h)));
}

void UIDialog::place(UIWidget *over)
{
    UIScreen *s = over->screen();
    UIWidget *root;
    UIPoint o = over->screenOrigin();
    UIRect f;

    CORE_VERIFY(s != NULL && !_running && !parent());
    root = s->root();
    root->addChild(this);   /* on top: above dock panels and floating ones */
    onExec();
    fitToContent();
    f = frameRect();
    /* resized larger, or smaller down to what its parts still work in */
    setMinimumSize(look()->frameSize(_layout->minimumSize()));
    /* Centred over `over`, inside the root. */
    setFrameRect(UIRect(CORE_CLAMP(o.x + (over->rect().w - f.w) / 2, 0,
                                   CORE_MAX(root->rect().w - f.w, 0)),
                        CORE_CLAMP(o.y + (over->rect().h - f.h) / 2, 0,
                                   CORE_MAX(root->rect().h - f.h, 0)),
                        f.w, f.h));
}

UICommandId UIDialog::exec(UIWidget *over)
{
    UIScreen *s = over->screen();
    place(over);
    _result = UI_COMMAND_CANCEL;
    _done = false;
    _running = true;
    s->runModal(this, &_done);   /* false = quitting: the result stays CANCEL */
    _running = false;
    parent()->removeChild(this);
    return _result;
}

void UIDialog::show(UIWidget *over)
{
    if (_over == NULL) {
        place(over);
        _over = over;
    } else {
        parent()->raiseChild(this);
    }
    setFocus();
}

void UIDialog::hide()
{
    bool active = this->active();
    if (_over == NULL) {
        return;
    }
    parent()->removeChild(this);
    if (active && !_over->setFocus() && _over->screen() != NULL) {
        _over->screen()->focusFirstIn(_over);
    }
    _over = NULL;
}

void UIDialog::onExec()
{
}

bool UIDialog::canEnd(UICommandId result)
{
    CORE_UNUSED(result);
    return true;
}

void UIDialog::end(UICommandId result)
{
    if (shown() && canEnd(result)) {
        hide();
    } else if (running() && canEnd(result)) {
        _result = result;
        result.isStandard(&_result);   /* refer to the literal, not to a button */
        _done = true;
    }
}

void UIDialog::close()
{
    end(UI_COMMAND_CANCEL);
}

/* The focus given to the dialog itself (opening) goes to its initial
 * control, if it can take it; otherwise to the first one (UIWindow). */
void UIDialog::onFocusChanged(bool focused)
{
    if (focused && _initialFocus && _initialFocus->setFocus()) {
        return;
    }
    UIWindow::onFocusChanged(focused);
}

bool UIDialog::onKey(const UIKeyEvent &e)
{
    const uint32_t mods = PLAT_MOD_SHIFT | PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SUPER;
    if (e.scancode == PLAT_SCANCODE_ESCAPE && !(e.modifiers & mods)) {
        end(UI_COMMAND_CANCEL);
        return true;
    }
    return UIWindow::onKey(e);
}

bool UIDialog::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_COMMAND && n.command.isStandard()) {
        end(n.command);
        return true;
    }
    return false;
}
