#include "ui/UIIcon.h"

static const UIRole ROLES[UI_ICON_COUNT] = {
    UI_ROLE_ICON,
#define UI_ICON_ROLE(name, role) UI_ROLE_##role,
    UI_ICON_LIST(UI_ICON_ROLE)
#undef UI_ICON_ROLE
};

UIRole UIIcons::role(UIIcon icon)
{
    return (unsigned)icon < UI_ICON_COUNT ? ROLES[icon] : UI_ROLE_ICON;
}
