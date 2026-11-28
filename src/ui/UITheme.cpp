#include "ui/UITheme.h"

#include "core/assert.h"

#include <string.h>

static const char *const ROLE_NAMES[UI_ROLE_COUNT] = {
#define UI_ROLE_NAME(name) #name,
    UI_ROLE_LIST(UI_ROLE_NAME)
#undef UI_ROLE_NAME
};

struct OptionInfo {
    const char  *name;
    UIOptionKind kind;
    int          min, max;
    const char  *choices;   /* "a,b,c" for UI_OPTION_CHOICE */
};

static const OptionInfo OPTIONS[UI_OPTION_COUNT] = {
#define UI_OPTION_INFO(name, kind, lo, hi, choices) { #name, kind, lo, hi, choices },
    UI_OPTION_LIST(UI_OPTION_INFO)
#undef UI_OPTION_INFO
};

/* Options of every theme unless its file changes them (the retro look
 * ignores them all). */
struct OptionValue {
    UIOption option;
    int      value;
};

static const OptionValue DEFAULT_OPTIONS[] = {
    { UI_OPTION_CORNER_RADIUS, 6 },   { UI_OPTION_CONTROL_RADIUS, 4 },
    { UI_OPTION_SHADOW, 1 },
    { UI_OPTION_TAB_STYLE, UI_TAB_UNDERLINE },
    { UI_OPTION_FOCUS_RING, 2 },      { UI_OPTION_SCROLLBAR_SIZE, 10 },
    { UI_OPTION_SCROLLBAR_ARROWS, 0 }, { UI_OPTION_LINE_SPACING, 0 },
};

UITheme::UITheme()
{
    int i;
    for (i = 0; i < UI_ROLE_COUNT; i++) {
        _colors[i] = 0;
    }
    for (i = 0; i < UI_OPTION_COUNT; i++) {
        _options[i] = OPTIONS[i].min;
    }
    for (i = 0; i < (int)CORE_ARRAY_COUNT(DEFAULT_OPTIONS); i++) {
        _options[DEFAULT_OPTIONS[i].option] = DEFAULT_OPTIONS[i].value;
    }
}

void UITheme::setOption(UIOption option, int value)
{
    _options[option] = CORE_CLAMP(value, OPTIONS[option].min, OPTIONS[option].max);
}

const char *UITheme::roleName(UIRole role)
{
    return (unsigned)role < UI_ROLE_COUNT ? ROLE_NAMES[role] : NULL;
}

const char *UITheme::optionName(UIOption option)
{
    return (unsigned)option < UI_OPTION_COUNT ? OPTIONS[option].name : NULL;
}

bool UITheme::optionFromName(const char *name, UIOption *option)
{
    int i;
    for (i = 0; i < UI_OPTION_COUNT; i++) {
        if (strcmp(OPTIONS[i].name, name) == 0) {
            *option = (UIOption)i;
            return true;
        }
    }
    return false;
}

UIOptionKind UITheme::optionKind(UIOption option)
{
    return OPTIONS[option].kind;
}

int UITheme::optionMin(UIOption option)
{
    return OPTIONS[option].min;
}

int UITheme::optionMax(UIOption option)
{
    return OPTIONS[option].max;
}

int UITheme::optionChoice(UIOption option, const char *name)
{
    const char *p = OPTIONS[option].choices;
    size_t len = strlen(name);
    int index = 0;

    if (OPTIONS[option].kind != UI_OPTION_CHOICE || len == 0) {
        return -1;
    }
    while (*p) {
        const char *end = strchr(p, ',');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        if (n == len && strncmp(p, name, n) == 0) {
            return index;
        }
        if (!end) {
            break;
        }
        p = end + 1;
        index++;
    }
    return -1;
}

bool UITheme::roleFromName(const char *name, UIRole *role)
{
    int i;
    for (i = 0; i < UI_ROLE_COUNT; i++) {
        if (strcmp(ROLE_NAMES[i], name) == 0) {
            *role = (UIRole)i;
            return true;
        }
    }
    return false;
}

static int hexDigit(char c)
{
    return c >= '0' && c <= '9' ? c - '0'
         : c >= 'a' && c <= 'f' ? c - 'a' + 10
         : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                : -1;
}

bool UITheme::parseColor(const char *text, UIColor *color)
{
    UIColor c = 0;
    int i;

    if (text[0] != '#' || strlen(text) != 7) {
        return false;
    }
    for (i = 1; i < 7; i++) {
        int d = hexDigit(text[i]);
        if (d < 0) {
            return false;
        }
        c = (c << 4) | (UIColor)d;
    }
    *color = c;
    return true;
}
