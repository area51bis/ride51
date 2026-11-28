#include "ui/UICommandId.h"

#include <string.h>

bool operator==(const UICommandId &a, const UICommandId &b)
{
    return strcmp(a.text(), b.text()) == 0;
}

bool UICommandId::isStandard(UICommandId *canonical) const
{
    static const char *const STANDARD[] = {
        UI_COMMAND_OK, UI_COMMAND_CANCEL, UI_COMMAND_YES, UI_COMMAND_NO
    };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(STANDARD); i++) {
        if (strcmp(text(), STANDARD[i]) == 0) {
            if (canonical) {
                *canonical = UICommandId(STANDARD[i]);
            }
            return true;
        }
    }
    return false;
}
