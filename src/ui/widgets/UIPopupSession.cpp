#include "ui/widgets/UIPopupSession.h"

#include "ui/UIScreen.h"

UIPopupSession::UIPopupSession() : _open(false)
{
    setTransient(true);
}

bool UIPopupSession::open(UIWidget *owner, UIWidget *focus)
{
    UIScreen *s = owner->screen();
    UIWidget *top;

    if (!s || _open) {
        return false;
    }
    for (top = owner; top->parent(); top = top->parent()) {
    }
    setRect(top->localRect());
    top->addChild(this);   /* last child: above everything */
    s->pushModal(this);
    _open = true;
    if (focus) {
        focus->setFocus();
    }
    return true;
}

void UIPopupSession::dismiss()
{
    UIScreen *s = screen();
    if (_open && s) {
        _open = false;
        s->destroyLater(this);   /* also pops the modal and restores the focus */
    }
}

bool UIPopupSession::onKey(const UIKeyEvent &e)
{
    CORE_UNUSED(e);
    return true;   /* keys never leave a modal popup */
}

bool UIPopupSession::onText(uint32_t codepoint, uint32_t modifiers)
{
    CORE_UNUSED(codepoint);
    CORE_UNUSED(modifiers);
    return true;
}

bool UIPopupSession::onMouse(const UIMouseEvent &e)
{
    if (e.kind == UI_MOUSE_DOWN) {
        dismiss();
    }
    return true;
}
