#include "ui/dock/UIDockNode.h"

UIOrientation uiDockSideOrientation(UIDockSide side)
{
    return side == UI_DOCK_LEFT || side == UI_DOCK_RIGHT ? UI_HORIZONTAL : UI_VERTICAL;
}

bool uiDockSideFirst(UIDockSide side)
{
    return side == UI_DOCK_LEFT || side == UI_DOCK_TOP;
}
