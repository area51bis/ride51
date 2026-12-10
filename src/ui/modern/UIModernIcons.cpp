#include "ui/modern/UIModernIcons.h"

#include "core/assert.h"

/* The names of the pictures, as their files are called (lower case, '-' for '_'). */
static const char *const ICON_NAMES[UI_ICON_COUNT] = {
    NULL,   /* UI_ICON_NONE */
#define UI_ICON_NAME(name, role) #name,
    UI_ICON_LIST(UI_ICON_NAME)
#undef UI_ICON_NAME
};
static const char *const MARK_NAMES[UI_MARK_COUNT] = {
#define UI_MARK_NAME(name) #name,
    UI_MODERN_MARK_LIST(UI_MARK_NAME)
#undef UI_MARK_NAME
};

/* A picture loaded. */
struct Picture {
    UIMask   mask;
    uint16_t rows[UIModernIcons::ICON_SIZE];
};

static Picture g_icons[UI_ICON_COUNT];
static Picture g_marks[UI_MARK_COUNT];
static bool    g_loaded;

/* data/icons/modern/<name>.pbm into `picture`. */
static bool loadPicture(const char *name, Picture *picture, CoreError *err)
{
    return UIMaskFile::load("modern", name, UIModernIcons::ICON_SIZE, UIModernIcons::ICON_SIZE,
                            &picture->mask, picture->rows, err);
}

bool UIModernIcons::load(CoreError *err)
{
    int i;
    if (g_loaded) {
        return true;
    }
    for (i = 1; i < UI_ICON_COUNT; i++) {
        if (!loadPicture(ICON_NAMES[i], &g_icons[i], err)) {
            return false;
        }
    }
    for (i = 0; i < UI_MARK_COUNT; i++) {
        if (!loadPicture(MARK_NAMES[i], &g_marks[i], err)) {
            return false;
        }
    }
    g_loaded = true;
    return true;
}

static void ensureLoaded()
{
    CoreError err;
    if (!g_loaded && !UIModernIcons::load(&err)) {
        core_panic("%s", err.message);
    }
}

const UIMask *UIModernIcons::mask(UIIcon icon)
{
    if ((unsigned)icon >= UI_ICON_COUNT || icon == UI_ICON_NONE) {
        return NULL;
    }
    ensureLoaded();
    return &g_icons[icon].mask;
}

const UIMask &UIModernIcons::mark(UIModernMark mark)
{
    CORE_VERIFY((unsigned)mark < UI_MARK_COUNT);
    ensureLoaded();
    return g_marks[mark].mask;
}
