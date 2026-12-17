#include "ui/UIFocusCommands.h"

#include "ui/UIScreen.h"

UIFocusCommands::UIFocusCommands(UIScreen *screen) : _screen(screen)
{
}

UICommandId UIFocusCommands::add(UICommandTable &table, UICommandId id, const char *label,
                                 UIShortcut shortcut)
{
    return table.add(id, label, shortcut, this);
}

/* The standard commands (D-031): the edit ones with Ctrl and a letter,
 * and the code editor's and the documents'. */
static const struct {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
    UIIcon      icon;
} STANDARD[] = {
    { UI_COMMAND_UNDO, "&Undo", 'z', PLAT_MOD_CTRL, UI_ICON_UNDO },
    { UI_COMMAND_REDO, "&Redo", 'y', PLAT_MOD_CTRL, UI_ICON_REDO },
    { UI_COMMAND_CUT, "Cu&t", 'x', PLAT_MOD_CTRL, UI_ICON_CUT },
    { UI_COMMAND_COPY, "&Copy", 'c', PLAT_MOD_CTRL, UI_ICON_COPY },
    { UI_COMMAND_PASTE, "&Paste", 'v', PLAT_MOD_CTRL, UI_ICON_PASTE },
    { UI_COMMAND_SELECT_ALL, "Select &all", 'a', PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_DUPLICATE, "&Duplicate line or selection", 'd', PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_DELETE_LINE, "De&lete line", 'k', PLAT_MOD_CTRL | PLAT_MOD_SHIFT,
      UI_ICON_NONE },
    { UI_COMMAND_MOVE_LINE_UP, "Move line &up", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_UP),
      PLAT_MOD_ALT | PLAT_MOD_SHIFT, UI_ICON_NONE },
    { UI_COMMAND_MOVE_LINE_DOWN, "Move line do&wn", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_DOWN),
      PLAT_MOD_ALT | PLAT_MOD_SHIFT, UI_ICON_NONE },
    { UI_COMMAND_CARET_ABOVE, "Clone caret a&bove", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_UP),
      PLAT_MOD_CTRL | PLAT_MOD_ALT, UI_ICON_NONE },
    { UI_COMMAND_CARET_BELOW, "Clone caret b&elow", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_DOWN),
      PLAT_MOD_CTRL | PLAT_MOD_ALT, UI_ICON_NONE },
    { UI_COMMAND_NEXT_OCCURRENCE, "Add selection for &next occurrence", 'j', PLAT_MOD_ALT,
      UI_ICON_NONE },
    { UI_COMMAND_ALL_OCCURRENCES, "Select all &occurrences", 'j',
      PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT, UI_ICON_NONE },
    { UI_COMMAND_COMPLETE, "&Complete", ' ', PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_DOCUMENTATION, "Quick &documentation", 'q', PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_PARAMETER_INFO, "Parameter &info", 'p', PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_EXTEND_SELECTION, "E&xtend selection", 'w', PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_SHRINK_SELECTION, "S&hrink selection", 'w', PLAT_MOD_CTRL | PLAT_MOD_SHIFT,
      UI_ICON_NONE },
    { UI_COMMAND_EXPAND_REGION, "&Expand", '+', PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_COLLAPSE_REGION, "&Collapse", '-', PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_EXPAND_ALL_REGIONS, "Expand &all", '+', PLAT_MOD_CTRL | PLAT_MOD_SHIFT,
      UI_ICON_NONE },
    { UI_COMMAND_COLLAPSE_ALL_REGIONS, "Collapse a&ll", '-', PLAT_MOD_CTRL | PLAT_MOD_SHIFT,
      UI_ICON_NONE },
    { UI_COMMAND_DOCUMENT_CLOSE, "&Close", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_F4),
      PLAT_MOD_CTRL, UI_ICON_NONE },
    { UI_COMMAND_DOCUMENT_NEXT, "&Next tab", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_RIGHT),
      PLAT_MOD_ALT, UI_ICON_NONE },
    { UI_COMMAND_DOCUMENT_PREVIOUS, "&Previous tab", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_LEFT),
      PLAT_MOD_ALT, UI_ICON_NONE },
};

void UIFocusCommands::addStandardCommands(UICommandTable &table)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(STANDARD); i++) {
        if (!table.exists(STANDARD[i].id)) {
            add(table, STANDARD[i].id, STANDARD[i].label,
                UIShortcut(STANDARD[i].key, STANDARD[i].modifiers));
            table.setIcon(STANDARD[i].id, STANDARD[i].icon);
        }
    }
}

void UIFocusCommands::takeStandardCommands(UICommandTable &table)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(STANDARD); i++) {
        if (table.exists(STANDARD[i].id)) {
            table.setHandler(STANDARD[i].id, this);
        }
    }
}

UIWidget *UIFocusCommands::target(UICommandId id, bool *enabled) const
{
    UIWidget *w;
    for (w = _screen->commandFocus(); w; w = w->parent()) {
        if (w->effectivelyEnabled() && w->focusCommandState(id, enabled)) {
            return w;
        }
    }
    return NULL;
}

bool UIFocusCommands::commandEnabled(UICommandId id)
{
    bool enabled = false;
    return target(id, &enabled) && enabled;
}

void UIFocusCommands::commandExecute(UICommandId id)
{
    bool enabled = false;
    UIWidget *w = target(id, &enabled);
    if (w && enabled) {
        w->runFocusCommand(id);
    }
}
