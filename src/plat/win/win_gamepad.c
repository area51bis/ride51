/*
 * Gamepads on Windows (plat/gamepad.h): XInput's four pads, and WinMM's joysticks for the
 * pads that are not XInput ones (those XInput has are left out of WinMM's list: their
 * vendor and product, from the HID devices whose name says "IG_", as SDL tells them).
 * XInput is loaded at run time (xinput1_4, else xinput1_3, else xinput9_1_0); without it
 * only WinMM's. An empty slot is looked at again once a second (asking XInput for an absent
 * pad is slow).
 */
#include "plat/gamepad.h"

#include "core/alloc.h"
#include "plat/time.h"
#include "plat/win/win_internal.h"

#include <mmsystem.h>
#include <stdio.h>
#include <string.h>
#include <xinput.h>

#define RESCAN_NS 1000000000u
#define WINMM_MAX 16

typedef DWORD(WINAPI *XInputGetStateFn)(DWORD, XINPUT_STATE *);

typedef enum SlotKind { SLOT_FREE, SLOT_XINPUT, SLOT_WINMM } SlotKind;

typedef struct Slot {
    SlotKind kind;
    UINT     id;    /* XInput's user index, or WinMM's joystick id */
    JOYCAPSW caps;  /* WinMM's */
    char     name[64];
} Slot;

struct PlatGamepads {
    Slot             slots[PLAT_GAMEPAD_MAX];
    HMODULE          xinput;
    XInputGetStateFn get_state;
    uint64_t         rescan_at;   /* plat_time_ns of the next look for new pads */
};

/* XInput's buttons and their controls. */
static const struct {
    WORD               mask;
    PlatGamepadControl control;
} XINPUT_BUTTONS[] = {
    { XINPUT_GAMEPAD_A, PLAT_GAMEPAD_SOUTH },
    { XINPUT_GAMEPAD_B, PLAT_GAMEPAD_EAST },
    { XINPUT_GAMEPAD_X, PLAT_GAMEPAD_WEST },
    { XINPUT_GAMEPAD_Y, PLAT_GAMEPAD_NORTH },
    { XINPUT_GAMEPAD_LEFT_SHOULDER, PLAT_GAMEPAD_LEFT_SHOULDER },
    { XINPUT_GAMEPAD_RIGHT_SHOULDER, PLAT_GAMEPAD_RIGHT_SHOULDER },
    { XINPUT_GAMEPAD_BACK, PLAT_GAMEPAD_BACK },
    { XINPUT_GAMEPAD_START, PLAT_GAMEPAD_START },
    { XINPUT_GAMEPAD_LEFT_THUMB, PLAT_GAMEPAD_LEFT_STICK },
    { XINPUT_GAMEPAD_RIGHT_THUMB, PLAT_GAMEPAD_RIGHT_STICK },
    { XINPUT_GAMEPAD_DPAD_UP, PLAT_GAMEPAD_DPAD_UP },
    { XINPUT_GAMEPAD_DPAD_DOWN, PLAT_GAMEPAD_DPAD_DOWN },
    { XINPUT_GAMEPAD_DPAD_LEFT, PLAT_GAMEPAD_DPAD_LEFT },
    { XINPUT_GAMEPAD_DPAD_RIGHT, PLAT_GAMEPAD_DPAD_RIGHT },
};

/* WinMM's buttons 1, 2... in order (a DirectInput pad's usual places). */
static const PlatGamepadControl WINMM_BUTTONS[] = {
    PLAT_GAMEPAD_SOUTH,         PLAT_GAMEPAD_EAST,           PLAT_GAMEPAD_WEST,
    PLAT_GAMEPAD_NORTH,         PLAT_GAMEPAD_LEFT_SHOULDER,  PLAT_GAMEPAD_RIGHT_SHOULDER,
    PLAT_GAMEPAD_LEFT_TRIGGER,  PLAT_GAMEPAD_RIGHT_TRIGGER,  PLAT_GAMEPAD_BACK,
    PLAT_GAMEPAD_START,         PLAT_GAMEPAD_LEFT_STICK,     PLAT_GAMEPAD_RIGHT_STICK,
};

static int16_t clamp_axis(long v)
{
    return (int16_t)(v < -PLAT_GAMEPAD_AXIS_MAX  ? -PLAT_GAMEPAD_AXIS_MAX
                     : v > PLAT_GAMEPAD_AXIS_MAX ? PLAT_GAMEPAD_AXIS_MAX
                                                 : v);
}

/* `value` of [min, max] as a stick's axis. */
static int16_t scale(DWORD value, UINT min, UINT max)
{
    long span = (long)max - (long)min;
    if (span <= 0) {
        return 0;
    }
    return clamp_axis((((long)value - (long)min) * 2 * PLAT_GAMEPAD_AXIS_MAX) / span -
                      PLAT_GAMEPAD_AXIS_MAX);
}

static bool slot_taken(const PlatGamepads *pads, SlotKind kind, UINT id)
{
    size_t i;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        if (pads->slots[i].kind == kind && pads->slots[i].id == id) {
            return true;
        }
    }
    return false;
}

static Slot *free_slot(PlatGamepads *pads)
{
    size_t i;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        if (pads->slots[i].kind == SLOT_FREE) {
            return &pads->slots[i];
        }
    }
    return NULL;
}

/* A hexadecimal number of 4 digits after `key` in `name` ("VID_045E"); -1: none. */
static long hex_after(const WCHAR *name, const WCHAR *key)
{
    const WCHAR *p = wcsstr(name, key);
    long v = 0;
    int i;
    if (p == NULL) {
        return -1;
    }
    p += wcslen(key);
    for (i = 0; i < 4; i++) {
        WCHAR c = p[i];
        int d = c >= L'0' && c <= L'9'   ? c - L'0'
                : c >= L'a' && c <= L'f' ? c - L'a' + 10
                : c >= L'A' && c <= L'F' ? c - L'A' + 10
                                         : -1;
        if (d < 0) {
            return -1;
        }
        v = v * 16 + d;
    }
    return v;
}

/* Whether the HID device of vendor `vid` and product `pid` is one of XInput's. */
static bool is_xinput_device(WORD vid, WORD pid)
{
    UINT count = 0, i;
    RAWINPUTDEVICELIST *list;
    bool found = false;
    if (GetRawInputDeviceList(NULL, &count, sizeof *list) != 0 || count == 0) {
        return false;
    }
    list = (RAWINPUTDEVICELIST *)core_alloc(count * sizeof *list);
    if (list == NULL) {
        return false;
    }
    count = GetRawInputDeviceList(list, &count, sizeof *list);
    if (count == (UINT)-1) {
        count = 0;   /* the list grew meanwhile: none this time */
    }
    for (i = 0; i < count && !found; i++) {
        WCHAR name[512];
        UINT size = CORE_ARRAY_COUNT(name);
        if (list[i].dwType != RIM_TYPEHID ||
            GetRawInputDeviceInfoW(list[i].hDevice, RIDI_DEVICENAME, name, &size) == (UINT)-1) {
            continue;
        }
        name[CORE_ARRAY_COUNT(name) - 1] = 0;
        found = wcsstr(name, L"IG_") != NULL && hex_after(name, L"VID_") == (long)vid &&
                hex_after(name, L"PID_") == (long)pid;
    }
    core_free(list);
    return found;
}

/* The pads connected since the last look, into the free slots. */
static void scan(PlatGamepads *pads)
{
    DWORD i;
    UINT j, count;
    Slot *slot;
    for (i = 0; pads->get_state != NULL && i < XUSER_MAX_COUNT; i++) {
        XINPUT_STATE st;
        if (!slot_taken(pads, SLOT_XINPUT, i) && (slot = free_slot(pads)) != NULL &&
            pads->get_state(i, &st) == ERROR_SUCCESS) {
            slot->kind = SLOT_XINPUT;
            slot->id = i;
            snprintf(slot->name, sizeof slot->name, "XInput controller %lu",
                     (unsigned long)i + 1);
        }
    }
    count = joyGetNumDevs();
    for (j = 0; j < count && j < WINMM_MAX; j++) {
        JOYINFOEX info;
        JOYCAPSW caps;
        if (slot_taken(pads, SLOT_WINMM, j) || (slot = free_slot(pads)) == NULL) {
            continue;
        }
        memset(&info, 0, sizeof info);
        info.dwSize = sizeof info;
        info.dwFlags = JOY_RETURNALL;
        if (joyGetPosEx(j, &info) != JOYERR_NOERROR ||
            joyGetDevCapsW(j, &caps, sizeof caps) != JOYERR_NOERROR ||
            is_xinput_device(caps.wMid, caps.wPid)) {
            continue;
        }
        slot->kind = SLOT_WINMM;
        slot->id = j;
        slot->caps = caps;
        if (WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, slot->name,
                                (int)sizeof slot->name, NULL, NULL) == 0) {
            slot->name[0] = '\0';
        }
    }
}

/* XInput's pad of `slot` into `s`; false when it is gone. */
static bool read_xinput(PlatGamepads *pads, const Slot *slot, PlatGamepadState *s)
{
    XINPUT_STATE st;
    size_t i;
    if (pads->get_state(slot->id, &st) != ERROR_SUCCESS) {
        return false;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(XINPUT_BUTTONS); i++) {
        if (st.Gamepad.wButtons & XINPUT_BUTTONS[i].mask) {
            s->held |= 1u << XINPUT_BUTTONS[i].control;
        }
    }
    s->axes[PLAT_GAMEPAD_AXIS_LEFT_X] = clamp_axis(st.Gamepad.sThumbLX);
    s->axes[PLAT_GAMEPAD_AXIS_LEFT_Y] = clamp_axis(-(long)st.Gamepad.sThumbLY);   /* up: - */
    s->axes[PLAT_GAMEPAD_AXIS_RIGHT_X] = clamp_axis(st.Gamepad.sThumbRX);
    s->axes[PLAT_GAMEPAD_AXIS_RIGHT_Y] = clamp_axis(-(long)st.Gamepad.sThumbRY);
    s->axes[PLAT_GAMEPAD_AXIS_LEFT_TRIGGER] =
        (int16_t)((long)st.Gamepad.bLeftTrigger * PLAT_GAMEPAD_AXIS_MAX / 255);
    s->axes[PLAT_GAMEPAD_AXIS_RIGHT_TRIGGER] =
        (int16_t)((long)st.Gamepad.bRightTrigger * PLAT_GAMEPAD_AXIS_MAX / 255);
    return true;
}

/* The POV hat's angle (hundredths of a degree, clockwise from up) as the D-pad. */
static uint32_t pov_dpad(DWORD pov)
{
    uint32_t held = 0;
    if (pov > 36000) {
        return 0;   /* centered (JOY_POVCENTERED) */
    }
    if (pov < 6750 || pov > 29250) {
        held |= 1u << PLAT_GAMEPAD_DPAD_UP;
    }
    if (pov > 2250 && pov < 15750) {
        held |= 1u << PLAT_GAMEPAD_DPAD_RIGHT;
    }
    if (pov > 11250 && pov < 24750) {
        held |= 1u << PLAT_GAMEPAD_DPAD_DOWN;
    }
    if (pov > 20250 && pov < 33750) {
        held |= 1u << PLAT_GAMEPAD_DPAD_LEFT;
    }
    return held;
}

/* WinMM's joystick of `slot` into `s`: X and Y the left stick, Z and R the right one (a
 * DirectInput pad's); false when it is gone. */
static bool read_winmm(const Slot *slot, PlatGamepadState *s)
{
    const JOYCAPSW *c = &slot->caps;
    JOYINFOEX info;
    size_t i;
    memset(&info, 0, sizeof info);
    info.dwSize = sizeof info;
    info.dwFlags = JOY_RETURNALL;
    if (joyGetPosEx(slot->id, &info) != JOYERR_NOERROR) {
        return false;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(WINMM_BUTTONS); i++) {
        if (info.dwButtons & (1u << i)) {
            s->held |= 1u << WINMM_BUTTONS[i];
        }
    }
    if (c->wCaps & JOYCAPS_HASPOV) {
        s->held |= pov_dpad(info.dwPOV);
    }
    s->axes[PLAT_GAMEPAD_AXIS_LEFT_X] = scale(info.dwXpos, c->wXmin, c->wXmax);
    s->axes[PLAT_GAMEPAD_AXIS_LEFT_Y] = scale(info.dwYpos, c->wYmin, c->wYmax);
    if (c->wCaps & JOYCAPS_HASZ) {
        s->axes[PLAT_GAMEPAD_AXIS_RIGHT_X] = scale(info.dwZpos, c->wZmin, c->wZmax);
    }
    if (c->wCaps & JOYCAPS_HASR) {
        s->axes[PLAT_GAMEPAD_AXIS_RIGHT_Y] = scale(info.dwRpos, c->wRmin, c->wRmax);
    }
    return true;
}

PlatGamepads *plat_gamepads_open(void)
{
    static const char *const LIBRARIES[] = { "xinput1_4.dll", "xinput1_3.dll",
                                             "xinput9_1_0.dll" };
    PlatGamepads *pads = CORE_NEW(PlatGamepads);
    size_t i;
    if (pads == NULL) {
        return NULL;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(LIBRARIES) && pads->xinput == NULL; i++) {
        pads->xinput = LoadLibraryA(LIBRARIES[i]);
    }
    if (pads->xinput != NULL) {
        pads->get_state = (XInputGetStateFn)(void (*)(void))GetProcAddress(pads->xinput,
                                                                          "XInputGetState");
    }
    return pads;
}

void plat_gamepads_close(PlatGamepads *pads)
{
    if (pads == NULL) {
        return;
    }
    if (pads->xinput != NULL) {
        FreeLibrary(pads->xinput);
    }
    core_free(pads);
}

void plat_gamepads_poll(PlatGamepads *pads, PlatGamepadState out[PLAT_GAMEPAD_MAX])
{
    uint64_t now = plat_time_ns();
    size_t i;
    if (now >= pads->rescan_at) {
        pads->rescan_at = now + RESCAN_NS;
        scan(pads);
    }
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        Slot *slot = &pads->slots[i];
        PlatGamepadState *s = &out[i];
        bool there;
        memset(s, 0, sizeof *s);
        there = slot->kind == SLOT_XINPUT  ? read_xinput(pads, slot, s)
                : slot->kind == SLOT_WINMM ? read_winmm(slot, s)
                                           : false;
        if (!there) {
            memset(s, 0, sizeof *s);
            slot->kind = SLOT_FREE;
            continue;
        }
        s->connected = true;
        memcpy(s->name, slot->name, sizeof s->name);
        plat_gamepad_derive(s);
    }
}
