#include "ui/retro/UIRetroIcons.h"

#include "core/assert.h"

/* The icons of the set, by name (their files'). */
static const struct {
    UIIcon      icon;
    const char *name;
} ICONS[] = {
    { UI_ICON_NEW, "new" },         { UI_ICON_OPEN, "open" },     { UI_ICON_SAVE, "save" },
    { UI_ICON_UNDO, "undo" },       { UI_ICON_REDO, "redo" },     { UI_ICON_CUT, "cut" },
    { UI_ICON_COPY, "copy" },       { UI_ICON_PASTE, "paste" },   { UI_ICON_FIND, "find" },
    { UI_ICON_BUILD, "build" },     { UI_ICON_RUN, "run" },       { UI_ICON_DEBUG, "debug" },
    { UI_ICON_RERUN, "rerun" },     { UI_ICON_RESUME, "resume" }, { UI_ICON_PAUSE, "pause" },
    { UI_ICON_STOP, "stop" },       { UI_ICON_CPU, "cpu" },       { UI_ICON_CLOCK, "clock" },
    { UI_ICON_MACHINE, "machine" }, { UI_ICON_ROM, "rom" },       { UI_ICON_PROJECT, "project" },
    { UI_ICON_SETTINGS, "settings" },
};

struct Picture {
    UIMask   mask;
    uint16_t rows[UIRetroIcons::HEIGHT];
};

static Picture       g_pictures[CORE_ARRAY_COUNT(ICONS)];
static const UIMask *g_byIcon[UI_ICON_COUNT];
static bool          g_loaded;

bool UIRetroIcons::load(CoreError *err)
{
    if (g_loaded) {
        return true;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ICONS); i++) {
        if (!UIMaskFile::load("retro", ICONS[i].name, WIDTH, HEIGHT, &g_pictures[i].mask,
                              g_pictures[i].rows, err)) {
            return false;
        }
        g_byIcon[ICONS[i].icon] = &g_pictures[i].mask;
    }
    g_loaded = true;
    return true;
}

const UIMask *UIRetroIcons::mask(UIIcon icon)
{
    CoreError err;
    if ((unsigned)icon >= UI_ICON_COUNT) {
        return NULL;
    }
    if (!g_loaded && !load(&err)) {
        core_panic("%s", err.message);
    }
    return g_byIcon[icon];
}
