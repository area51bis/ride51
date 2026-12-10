#include "plat/mac/mac_keymap.h"

#include <Carbon/Carbon.h>

/* macOS virtual key code -> USB HID usage; unlisted codes are
 * PLAT_SCANCODE_UNKNOWN (0). Mac keyboards have no Insert: Help, where it
 * was, stands for it. */
static uint8_t g_mac_to_hid[128];

static const struct { uint8_t mac, hid; } MAC_KEYS[] = {
    { kVK_ANSI_A, PLAT_SCANCODE_A }, { kVK_ANSI_B, PLAT_SCANCODE_B },
    { kVK_ANSI_C, PLAT_SCANCODE_C }, { kVK_ANSI_D, PLAT_SCANCODE_D },
    { kVK_ANSI_E, PLAT_SCANCODE_E }, { kVK_ANSI_F, PLAT_SCANCODE_F },
    { kVK_ANSI_G, PLAT_SCANCODE_G }, { kVK_ANSI_H, PLAT_SCANCODE_H },
    { kVK_ANSI_I, PLAT_SCANCODE_I }, { kVK_ANSI_J, PLAT_SCANCODE_J },
    { kVK_ANSI_K, PLAT_SCANCODE_K }, { kVK_ANSI_L, PLAT_SCANCODE_L },
    { kVK_ANSI_M, PLAT_SCANCODE_M }, { kVK_ANSI_N, PLAT_SCANCODE_N },
    { kVK_ANSI_O, PLAT_SCANCODE_O }, { kVK_ANSI_P, PLAT_SCANCODE_P },
    { kVK_ANSI_Q, PLAT_SCANCODE_Q }, { kVK_ANSI_R, PLAT_SCANCODE_R },
    { kVK_ANSI_S, PLAT_SCANCODE_S }, { kVK_ANSI_T, PLAT_SCANCODE_T },
    { kVK_ANSI_U, PLAT_SCANCODE_U }, { kVK_ANSI_V, PLAT_SCANCODE_V },
    { kVK_ANSI_W, PLAT_SCANCODE_W }, { kVK_ANSI_X, PLAT_SCANCODE_X },
    { kVK_ANSI_Y, PLAT_SCANCODE_Y }, { kVK_ANSI_Z, PLAT_SCANCODE_Z },
    { kVK_ANSI_1, PLAT_SCANCODE_1 }, { kVK_ANSI_2, PLAT_SCANCODE_2 },
    { kVK_ANSI_3, PLAT_SCANCODE_3 }, { kVK_ANSI_4, PLAT_SCANCODE_4 },
    { kVK_ANSI_5, PLAT_SCANCODE_5 }, { kVK_ANSI_6, PLAT_SCANCODE_6 },
    { kVK_ANSI_7, PLAT_SCANCODE_7 }, { kVK_ANSI_8, PLAT_SCANCODE_8 },
    { kVK_ANSI_9, PLAT_SCANCODE_9 }, { kVK_ANSI_0, PLAT_SCANCODE_0 },
    { kVK_Return, PLAT_SCANCODE_RETURN }, { kVK_Escape, PLAT_SCANCODE_ESCAPE },
    { kVK_Delete, PLAT_SCANCODE_BACKSPACE }, { kVK_Tab, PLAT_SCANCODE_TAB },
    { kVK_Space, PLAT_SCANCODE_SPACE }, { kVK_ANSI_Minus, PLAT_SCANCODE_MINUS },
    { kVK_ANSI_Equal, PLAT_SCANCODE_EQUALS }, { kVK_ANSI_LeftBracket, PLAT_SCANCODE_LEFTBRACKET },
    { kVK_ANSI_RightBracket, PLAT_SCANCODE_RIGHTBRACKET },
    { kVK_ANSI_Backslash, PLAT_SCANCODE_BACKSLASH },
    { kVK_ANSI_Semicolon, PLAT_SCANCODE_SEMICOLON },
    { kVK_ANSI_Quote, PLAT_SCANCODE_APOSTROPHE }, { kVK_ANSI_Grave, PLAT_SCANCODE_GRAVE },
    { kVK_ISO_Section, PLAT_SCANCODE_NONUSBACKSLASH }, { kVK_ANSI_Comma, PLAT_SCANCODE_COMMA },
    { kVK_ANSI_Period, PLAT_SCANCODE_PERIOD }, { kVK_ANSI_Slash, PLAT_SCANCODE_SLASH },
    { kVK_CapsLock, PLAT_SCANCODE_CAPSLOCK },
    { kVK_F1, PLAT_SCANCODE_F1 }, { kVK_F2, PLAT_SCANCODE_F2 }, { kVK_F3, PLAT_SCANCODE_F3 },
    { kVK_F4, PLAT_SCANCODE_F4 }, { kVK_F5, PLAT_SCANCODE_F5 }, { kVK_F6, PLAT_SCANCODE_F6 },
    { kVK_F7, PLAT_SCANCODE_F7 }, { kVK_F8, PLAT_SCANCODE_F8 }, { kVK_F9, PLAT_SCANCODE_F9 },
    { kVK_F10, PLAT_SCANCODE_F10 }, { kVK_F11, PLAT_SCANCODE_F11 },
    { kVK_F12, PLAT_SCANCODE_F12 }, { kVK_F13, PLAT_SCANCODE_PRINTSCREEN },
    { kVK_F14, PLAT_SCANCODE_SCROLLLOCK }, { kVK_F15, PLAT_SCANCODE_PAUSE },
    { kVK_Help, PLAT_SCANCODE_INSERT }, { kVK_Home, PLAT_SCANCODE_HOME },
    { kVK_PageUp, PLAT_SCANCODE_PAGEUP }, { kVK_ForwardDelete, PLAT_SCANCODE_DELETE },
    { kVK_End, PLAT_SCANCODE_END }, { kVK_PageDown, PLAT_SCANCODE_PAGEDOWN },
    { kVK_RightArrow, PLAT_SCANCODE_RIGHT }, { kVK_LeftArrow, PLAT_SCANCODE_LEFT },
    { kVK_DownArrow, PLAT_SCANCODE_DOWN }, { kVK_UpArrow, PLAT_SCANCODE_UP },
    { kVK_ANSI_KeypadClear, PLAT_SCANCODE_NUMLOCK },
    { kVK_ANSI_KeypadDivide, PLAT_SCANCODE_KP_DIVIDE },
    { kVK_ANSI_KeypadMultiply, PLAT_SCANCODE_KP_MULTIPLY },
    { kVK_ANSI_KeypadMinus, PLAT_SCANCODE_KP_MINUS },
    { kVK_ANSI_KeypadPlus, PLAT_SCANCODE_KP_PLUS },
    { kVK_ANSI_KeypadEnter, PLAT_SCANCODE_KP_ENTER },
    { kVK_ANSI_Keypad1, PLAT_SCANCODE_KP_1 }, { kVK_ANSI_Keypad2, PLAT_SCANCODE_KP_2 },
    { kVK_ANSI_Keypad3, PLAT_SCANCODE_KP_3 }, { kVK_ANSI_Keypad4, PLAT_SCANCODE_KP_4 },
    { kVK_ANSI_Keypad5, PLAT_SCANCODE_KP_5 }, { kVK_ANSI_Keypad6, PLAT_SCANCODE_KP_6 },
    { kVK_ANSI_Keypad7, PLAT_SCANCODE_KP_7 }, { kVK_ANSI_Keypad8, PLAT_SCANCODE_KP_8 },
    { kVK_ANSI_Keypad9, PLAT_SCANCODE_KP_9 }, { kVK_ANSI_Keypad0, PLAT_SCANCODE_KP_0 },
    { kVK_ANSI_KeypadDecimal, PLAT_SCANCODE_KP_PERIOD },
    { kVK_Shift, PLAT_SCANCODE_LSHIFT }, { kVK_RightShift, PLAT_SCANCODE_RSHIFT },
    { kVK_Control, PLAT_SCANCODE_LCTRL }, { kVK_RightControl, PLAT_SCANCODE_RCTRL },
    { kVK_Option, PLAT_SCANCODE_LALT }, { kVK_RightOption, PLAT_SCANCODE_RALT },
    { kVK_Command, PLAT_SCANCODE_LGUI }, { 0x36 /* right Command */, PLAT_SCANCODE_RGUI },
};

void mac_keymap_init(void)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MAC_KEYS); i++) {
        g_mac_to_hid[MAC_KEYS[i].mac] = MAC_KEYS[i].hid;
    }
    if (KBGetLayoutType(LMGetKbdType()) == kKeyboardISO) {
        g_mac_to_hid[kVK_ISO_Section] = PLAT_SCANCODE_GRAVE;
        g_mac_to_hid[kVK_ANSI_Grave] = PLAT_SCANCODE_NONUSBACKSLASH;
    }
}

PlatScancode mac_scancode_from_keycode(unsigned keycode)
{
    return keycode < CORE_ARRAY_COUNT(g_mac_to_hid) ? (PlatScancode)g_mac_to_hid[keycode]
                                                    : PLAT_SCANCODE_UNKNOWN;
}

/* The keys that are keys whatever character the layout gives them: the control keys, the
 * function, navigation and modifier keys and the keypad (as X11 has them); of the keys from
 * Caps Lock up, only the ISO key beside left Shift types. */
static bool special(PlatScancode sc)
{
    return sc == PLAT_SCANCODE_UNKNOWN || sc == PLAT_SCANCODE_RETURN ||
           sc == PLAT_SCANCODE_ESCAPE || sc == PLAT_SCANCODE_BACKSPACE ||
           sc == PLAT_SCANCODE_TAB ||
           (sc >= PLAT_SCANCODE_CAPSLOCK && sc != PLAT_SCANCODE_NONUSBACKSLASH);
}

PlatKey mac_logical_key(unsigned keycode, PlatScancode sc)
{
    TISInputSourceRef source;
    CFDataRef         layout;
    UInt32            dead = 0;
    UniChar           chars[4];
    UniCharCount      length = 0;

    if (special(sc)) {
        return PLAT_KEY_FROM_SCANCODE(sc);
    }
    source = TISCopyCurrentKeyboardLayoutInputSource();
    if (!source) {
        return PLAT_KEY_FROM_SCANCODE(sc);
    }
    layout = (CFDataRef)TISGetInputSourceProperty(source, kTISPropertyUnicodeKeyLayoutData);
    if (layout) {
        /* no modifiers, and a dead key's own character rather than a pending accent */
        UCKeyTranslate((const UCKeyboardLayout *)(const void *)CFDataGetBytePtr(layout),
                       (UInt16)keycode, kUCKeyActionDisplay, 0, LMGetKbdType(),
                       kUCKeyTranslateNoDeadKeysMask, &dead, 4, &length, chars);
    }
    CFRelease(source);
    if (length == 1 && chars[0] >= 0x20 && chars[0] != 0x7F &&
        (chars[0] < 0xD800 || chars[0] > 0xDFFF)) {
        return (PlatKey)chars[0];
    }
    return PLAT_KEY_FROM_SCANCODE(sc);
}
