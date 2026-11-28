#include "ui/widgets/UIPopupMenu.h"

#include "ui/UIScreen.h"
#include "ui/widgets/UIMenuSession.h"

/* A session with one menu it owns, opened at a point. */
class UIPopupMenuSession : public UIMenuSession {
public:
    UIPopupMenuSession(UICommandTable *commands, UIMenu *menu)
        : UIMenuSession(commands), _menu(menu)
    {
    }

    virtual ~UIPopupMenuSession()
    {
        closePopups(0);   /* the popups refer to the menu */
        delete _menu;
    }

    /* Opens the session and the menu's popup at `at` (screen units).
     * Returns false when the session could not open (it is still the
     * caller's). Once open it belongs to the screen, even if the popup
     * could not be shown (then it is dismissed at once). */
    bool start(UIWidget *owner, UIPoint at)
    {
        if (!open(owner)) {
            return false;
        }
        openPopup(_menu, at);
        if (depth() == 0) {
            dismiss();
        }
        return true;
    }

private:
    UIMenu *_menu;
};

bool UIPopupMenu::show(UIWidget *owner, UIMenu *menu, UIPoint at)
{
    UIScreen *s = owner->screen();
    UIPopupMenuSession *session;
    UIPoint origin = owner->screenOrigin();

    if (!s || !s->commands() || menu->count() == 0) {
        delete menu;
        return false;
    }
    session = new UIPopupMenuSession(s->commands(), menu);
    /* The session covers the root, whose origin is the screen's. */
    if (!session->start(owner, UIPoint(origin.x + at.x, origin.y + at.y))) {
        delete session;   /* never opened: still ours */
        return false;
    }
    return session->isOpen();
}
