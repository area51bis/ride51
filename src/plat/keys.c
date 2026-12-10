#include "plat/keys.h"

#include <string.h>

typedef struct ScancodeName {
    PlatScancode code;
    const char  *name;
} ScancodeName;

static const ScancodeName g_names[] = {
#define PLAT_SCANCODE_NAME(name, usage) { PLAT_SCANCODE_##name, #name },
    PLAT_SCANCODE_LIST(PLAT_SCANCODE_NAME)
#undef PLAT_SCANCODE_NAME
};

const char *plat_scancode_name(PlatScancode sc)
{
    /* Names are only needed for diagnostics and key-binding UIs, so a
     * linear search over ~110 entries is fine. */
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(g_names); i++) {
        if (g_names[i].code == sc) {
            return g_names[i].name;
        }
    }
    return "UNKNOWN";
}

PlatScancode plat_scancode_from_name(const char *name)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(g_names); i++) {
        if (strcmp(g_names[i].name, name) == 0) {
            return g_names[i].code;
        }
    }
    return PLAT_SCANCODE_UNKNOWN;
}

/* The keys whose label is not their name. */
static const ScancodeName g_labels[] = {
    { PLAT_SCANCODE_RETURN, "Enter" },
    { PLAT_SCANCODE_ESCAPE, "Esc" },            { PLAT_SCANCODE_BACKSPACE, "Backspace" },
    { PLAT_SCANCODE_TAB, "Tab" },               { PLAT_SCANCODE_SPACE, "Space" },
    { PLAT_SCANCODE_MINUS, "-" },               { PLAT_SCANCODE_EQUALS, "=" },
    { PLAT_SCANCODE_LEFTBRACKET, "[" },         { PLAT_SCANCODE_RIGHTBRACKET, "]" },
    { PLAT_SCANCODE_BACKSLASH, "\\" },          { PLAT_SCANCODE_NONUSHASH, "#" },
    { PLAT_SCANCODE_SEMICOLON, ";" },           { PLAT_SCANCODE_APOSTROPHE, "'" },
    { PLAT_SCANCODE_GRAVE, "`" },               { PLAT_SCANCODE_COMMA, "," },
    { PLAT_SCANCODE_PERIOD, "." },              { PLAT_SCANCODE_SLASH, "/" },
    { PLAT_SCANCODE_CAPSLOCK, "Caps Lock" },    { PLAT_SCANCODE_PRINTSCREEN, "Print Screen" },
    { PLAT_SCANCODE_SCROLLLOCK, "Scroll Lock" }, { PLAT_SCANCODE_PAUSE, "Pause" },
    { PLAT_SCANCODE_INSERT, "Insert" },         { PLAT_SCANCODE_HOME, "Home" },
    { PLAT_SCANCODE_PAGEUP, "Page Up" },        { PLAT_SCANCODE_DELETE, "Delete" },
    { PLAT_SCANCODE_END, "End" },               { PLAT_SCANCODE_PAGEDOWN, "Page Down" },
    { PLAT_SCANCODE_RIGHT, "Right" },           { PLAT_SCANCODE_LEFT, "Left" },
    { PLAT_SCANCODE_DOWN, "Down" },             { PLAT_SCANCODE_UP, "Up" },
    { PLAT_SCANCODE_NUMLOCK, "Num Lock" },      { PLAT_SCANCODE_KP_DIVIDE, "Keypad /" },
    { PLAT_SCANCODE_KP_MULTIPLY, "Keypad *" },  { PLAT_SCANCODE_KP_MINUS, "Keypad -" },
    { PLAT_SCANCODE_KP_PLUS, "Keypad +" },      { PLAT_SCANCODE_KP_ENTER, "Keypad Enter" },
    { PLAT_SCANCODE_KP_1, "Keypad 1" },         { PLAT_SCANCODE_KP_2, "Keypad 2" },
    { PLAT_SCANCODE_KP_3, "Keypad 3" },         { PLAT_SCANCODE_KP_4, "Keypad 4" },
    { PLAT_SCANCODE_KP_5, "Keypad 5" },         { PLAT_SCANCODE_KP_6, "Keypad 6" },
    { PLAT_SCANCODE_KP_7, "Keypad 7" },         { PLAT_SCANCODE_KP_8, "Keypad 8" },
    { PLAT_SCANCODE_KP_9, "Keypad 9" },         { PLAT_SCANCODE_KP_0, "Keypad 0" },
    { PLAT_SCANCODE_KP_PERIOD, "Keypad ." },    { PLAT_SCANCODE_NONUSBACKSLASH, "<" },
    { PLAT_SCANCODE_APPLICATION, "Menu" },      { PLAT_SCANCODE_LCTRL, "Left Ctrl" },
    { PLAT_SCANCODE_LSHIFT, "Left Shift" },     { PLAT_SCANCODE_LALT, "Left Alt" },
    { PLAT_SCANCODE_LGUI, "Left Super" },       { PLAT_SCANCODE_RCTRL, "Right Ctrl" },
    { PLAT_SCANCODE_RSHIFT, "Right Shift" },    { PLAT_SCANCODE_RALT, "Right Alt" },
    { PLAT_SCANCODE_RGUI, "Right Super" },
};

const char *plat_scancode_label(PlatScancode sc)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(g_labels); i++) {
        if (g_labels[i].code == sc) {
            return g_labels[i].name;
        }
    }
    return strcmp(plat_scancode_name(sc), "UNKNOWN") == 0 ? "Unknown" : plat_scancode_name(sc);
}
