#include "ui/modern/UIModernIcons.h"

#include "app/dirs.h"
#include "core/alloc.h"
#include "core/assert.h"

#include <ctype.h>
#include <string.h>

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

/* The number at *p (after blanks and comments), or -1. */
static int pbmNumber(const char **p, const char *end)
{
    int n = -1;
    for (;;) {
        while (*p < end && isspace((unsigned char)**p)) {
            (*p)++;
        }
        if (*p < end && **p == '#') {
            while (*p < end && **p != '\n') {
                (*p)++;
            }
            continue;
        }
        break;
    }
    while (*p < end && **p >= '0' && **p <= '9' && n < 1000) {
        n = (n < 0 ? 0 : n * 10) + (**p - '0');
        (*p)++;
    }
    return n;
}

bool UIModernIcons::parsePbm(const char *data, size_t size, UIMask *out, uint16_t *rows)
{
    const char *p = data, *end = data + size;
    int         w, h, y, bytes;
    if (size < 2 || p[0] != 'P' || p[1] != '4') {
        return false;
    }
    p += 2;
    w = pbmNumber(&p, end);
    h = pbmNumber(&p, end);
    if (w <= 0 || h <= 0 || w > ICON_SIZE || h > ICON_SIZE || p == end ||
        !isspace((unsigned char)*p)) {
        return false;
    }
    p++;   /* one blank before the bits */
    bytes = (w + 7) / 8;
    if ((size_t)(end - p) < (size_t)(bytes * h)) {
        return false;
    }
    for (y = 0; y < h; y++, p += bytes) {
        uint16_t row = (uint16_t)((unsigned char)p[0] << 8);
        if (bytes > 1) {
            row = (uint16_t)(row | (unsigned char)p[1]);
        }
        rows[y] = (uint16_t)(row & (0xFFFFu << (16 - w)));   /* the padding is not ink */
    }
    out->width = (uint8_t)w;
    out->height = (uint8_t)h;
    out->rows = rows;
    return true;
}

/* data/icons/<name>.pbm into `picture`. */
static bool loadPicture(const char *name, Picture *picture, CoreError *err)
{
    char       file[64];
    char      *data = NULL;
    size_t     size = 0, i;
    bool       ok;
    for (i = 0; name[i] && i < sizeof file - 5; i++) {
        file[i] = name[i] == '_' ? '-' : (char)tolower((unsigned char)name[i]);
    }
    strcpy(file + i, ".pbm");
    if (app_dir_read(APP_DIR_ICONS, file, &data, &size, err) != CORE_STATUS_OK) {
        return false;
    }
    ok = UIModernIcons::parsePbm(data, size, &picture->mask, picture->rows);
    core_free(data);
    if (!ok) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR,
                       "data/icons/%s: not a binary PBM of at most %dx%d pixels", file,
                       (int)UIModernIcons::ICON_SIZE, (int)UIModernIcons::ICON_SIZE);
    }
    return ok;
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
