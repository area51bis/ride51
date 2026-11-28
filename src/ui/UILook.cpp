#include "ui/UILook.h"

#include "core/str.h"

#include <string.h>

UILook::~UILook()
{
}

UIRole uiProblemRole(UIProblemSeverity severity)
{
    static const UIRole ROLES[UI_PROBLEM_SEVERITY_COUNT] = { UI_ROLE_DIAG_NOTE,
                                                             UI_ROLE_DIAG_WARNING,
                                                             UI_ROLE_DIAG_ERROR };
    return ROLES[severity];
}

void UILook::applyTheme(const UITheme &theme)
{
    CORE_UNUSED(theme);   /* metrics that do not depend on the theme */
}

UISize UILook::outerSize(InnerRect inner, const UISize &content) const
{
    const int PROBE = 10000;   /* larger than any chrome */
    UIRect in = (this->*inner)(UIRect(0, 0, PROBE, PROBE));
    return UISize(content.w + PROBE - in.w, content.h + PROBE - in.h);
}

UIControlState UILook::controlState(const UIWidget &w, bool pressed)
{
    UIControlState st;
    st.enabled = w.effectivelyEnabled();
    st.focused = w.hasFocus();
    st.pressed = pressed && st.enabled;
    return st;
}

/* ---- Looks without a toolbar --------------------------------------------- */

void UILook::paintNoDocuments(UIPaintContext &ctx, const UIRect &r) const
{
    ctx.painter->fillRect(r, ctx.theme->color(UI_ROLE_EDITOR_BG));
}

void UILook::panelTheme(const UITheme &theme, UITheme *out) const
{
    *out = theme;
    out->setColor(UI_ROLE_LIST_BG, theme.color(UI_ROLE_EDITOR_BG));
    out->setColor(UI_ROLE_GUTTER_BG, theme.color(UI_ROLE_EDITOR_BG));
    out->setColor(UI_ROLE_LIST_FG, theme.color(UI_ROLE_EDITOR_FG));
    /* titled parts (UIPanel, UISections) on that background: the text's colour, lines in
     * the line numbers' */
    out->setColor(UI_ROLE_PANEL_TITLE, theme.color(UI_ROLE_EDITOR_FG));
    out->setColor(UI_ROLE_PANEL_FRAME, theme.color(UI_ROLE_GUTTER_FG));
}

bool UILook::hasToolBar() const
{
    return false;
}

int UILook::toolBarHeight() const
{
    return 0;
}

int UILook::toolBarStart() const
{
    return 0;
}

int UILook::toolItemWidth(const UIToolItemView &item) const
{
    CORE_UNUSED(item);
    return 0;
}

int UILook::toolBarMoreWidth() const
{
    return 0;
}

void UILook::paintToolBar(UIPaintContext &ctx, const UIRect &bar, const UIToolItemView *items,
                          int count, int pressed, bool more) const
{
    CORE_UNUSED(ctx);
    CORE_UNUSED(bar);
    CORE_UNUSED(items);
    CORE_UNUSED(count);
    CORE_UNUSED(pressed);
    CORE_UNUSED(more);
}

bool uiTextLineSelected(const UITextLineView &view, int c)
{
    int i;
    for (i = 0; i < view.selectionCount; i++) {
        if (c >= view.selections[2 * i] && c < view.selections[2 * i + 1]) {
            return true;
        }
    }
    return false;
}
