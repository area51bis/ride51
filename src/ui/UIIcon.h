/*
 * ui/UIIcon.h - Icons of commands and tree nodes (D-036).
 *
 * An icon is an id; each look decides how to draw it. The modern look
 * draws a small picture in the icon's color role (toolbars show icons,
 * menus and trees show them before the text); the retro look keeps text.
 * The color roles are theme roles (ICON, ICON_BLUE…), so themes tint
 * them like everything else.
 *
 * ENTRY(name, role) - one place lists the icons and their colors.
 */
#ifndef UI_ICON_H
#define UI_ICON_H

#include "ui/UITheme.h"

#define UI_ICON_LIST(ENTRY)                                                    \
    ENTRY(NEW, ICON) ENTRY(OPEN, ICON_YELLOW) ENTRY(SAVE, ICON_BLUE)           \
    ENTRY(CUT, ICON) ENTRY(COPY, ICON) ENTRY(PASTE, ICON)                      \
    ENTRY(UNDO, ICON) ENTRY(REDO, ICON) ENTRY(FIND, ICON)                      \
    ENTRY(BUILD, ICON_GREEN) ENTRY(RUN, ICON_GREEN) ENTRY(DEBUG, ICON_GREEN)   \
    ENTRY(RERUN, ICON_GREEN) ENTRY(RESUME, ICON_GREEN) ENTRY(PAUSE, ICON)      \
    ENTRY(CPU, ICON) ENTRY(CLOCK, ICON) ENTRY(MACHINE, ICON) ENTRY(ROM, ICON)  \
    ENTRY(STOP, ICON_RED)                                                      \
    ENTRY(FOLDER, ICON_YELLOW) ENTRY(FILE, ICON) ENTRY(PROJECT, ICON_GREEN)    \
    ENTRY(ERROR, ICON_RED) ENTRY(WARNING, ICON_YELLOW) ENTRY(INFO, ICON_BLUE)  \
    ENTRY(SETTINGS, ICON) ENTRY(SPLIT, ICON) ENTRY(CASCADE, ICON)              \
    ENTRY(TILE, ICON) ENTRY(CLEAR, ICON)

enum UIIcon {
    UI_ICON_NONE,
#define UI_ICON_ENUM(name, role) UI_ICON_##name,
    UI_ICON_LIST(UI_ICON_ENUM)
#undef UI_ICON_ENUM
    UI_ICON_COUNT
};

class UIIcons {
public:
    /* The theme role an icon is drawn in (ICON for UI_ICON_NONE). */
    static UIRole role(UIIcon icon);
};

#endif /* UI_ICON_H */
