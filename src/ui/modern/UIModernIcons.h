/*
 * ui/modern/UIModernIcons.h - The modern look's pictures: the icons of
 * commands and tree nodes (UIIcon) and the look's own marks (UIModernMark:
 * check boxes, window buttons, chevrons). Monochrome masks (UIMask: a bit a
 * pixel), at most ICON_SIZE units square, drawn centred in their box in a
 * color of the theme.
 *
 * They are files of the programs' own (D-078, D-107): data/icons/modern/
 * (UIMaskFile). All are read the first time one is asked for, or by
 * load(); a program that cannot read them stops.
 *
 * Thread-safety: UI thread only; read-only once loaded.
 */
#ifndef UI_MODERN_ICONS_H
#define UI_MODERN_ICONS_H

#include "core/status.h"
#include "ui/UIIcon.h"
#include "ui/modern/UIPixelPainter.h"

/* ENTRY(name) - the look's marks. */
#define UI_MODERN_MARK_LIST(ENTRY)                                              \
    ENTRY(CHECK) ENTRY(DASH) ENTRY(CLOSE) ENTRY(ZOOM) ENTRY(RESTORE) ENTRY(HIDE) \
    ENTRY(MORE) ENTRY(CHEVRON_RIGHT) ENTRY(CHEVRON_LEFT) ENTRY(CHEVRON_DOWN)     \
    ENTRY(CHEVRON_UP)

enum UIModernMark {
#define UI_MODERN_MARK_ENUM(name) UI_MARK_##name,
    UI_MODERN_MARK_LIST(UI_MODERN_MARK_ENUM)
#undef UI_MODERN_MARK_ENUM
    UI_MARK_COUNT
};

class UIModernIcons {
public:
    enum { ICON_SIZE = 16 };

    /* Reads every picture (once: later calls do nothing); false, and `err` names the file,
     * if one cannot be read or is not a PBM of at most ICON_SIZE x ICON_SIZE. */
    static bool load(CoreError *err);

    /* An icon's mask; NULL for UI_ICON_NONE. */
    static const UIMask *mask(UIIcon icon);
    static const UIMask &mark(UIModernMark mark);
};

#endif /* UI_MODERN_ICONS_H */
