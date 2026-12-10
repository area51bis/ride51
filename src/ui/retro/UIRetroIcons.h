/*
 * ui/retro/UIRetroIcons.h - The retro look's icons (D-107): its own set, a
 * character cell each (at most 8 x 16 pixels, drawn centred in the cell in
 * the cell's colors, UICellPainter::putIcon), for the icons a tool shows
 * (the toolbar's, a panel's row, a project's mark); the others have none
 * there (their text shows, D-036).
 *
 * They are files of the programs' own (D-078): data/icons/retro/
 * (UIMaskFile). All are read the first time one is asked for, or by load();
 * a program that cannot read them stops.
 *
 * Thread-safety: UI thread only; read-only once loaded.
 */
#ifndef UI_RETRO_ICONS_H
#define UI_RETRO_ICONS_H

#include "ui/UIIcon.h"
#include "ui/UIMask.h"

class UIRetroIcons {
public:
    enum { WIDTH = 8, HEIGHT = 16 };

    /* Reads every icon (once); false, and `err` names the file, if one cannot be read. */
    static bool load(CoreError *err);
    /* An icon's picture; NULL for an icon the set has not (and UI_ICON_NONE). */
    static const UIMask *mask(UIIcon icon);
};

#endif /* UI_RETRO_ICONS_H */
