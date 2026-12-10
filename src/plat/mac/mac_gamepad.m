/*
 * Gamepads on macOS (plat/gamepad.h), in Objective-C with manual reference counting:
 * GameController's extended gamepads (Xbox, PlayStation, MFi pads: their controls in their
 * places), from macOS 11; and IOKit's HID joysticks and gamepads for the others (all of them
 * before macOS 11), their buttons in order as WinMM's on Windows, X and Y the left stick, Z and
 * Rz (or Rx and Ry) the right one, the hat the D-pad. A HID device GameController takes
 * ([GCController supportsHIDDevice:]) is left to it.
 *
 * GameController's values come on the main queue, which the display's event loop serves;
 * shouldMonitorBackgroundEvents keeps them coming while another application (the IDE, with
 * the emulator's window inside) is in front. HID devices come and go through the manager's
 * callbacks, run in a mode of our own at each poll; their values are read when polled.
 *
 * What macOS 11 added is asked for by name at run time (respondsToSelector:), so the sources
 * build with an older SDK too: GameController is used only where supportsHIDDevice: is.
 */
#import <Foundation/Foundation.h>
#import <GameController/GameController.h>
#include <IOKit/hid/IOHIDLib.h>
#include <objc/message.h>

#include "plat/gamepad.h"

#include "core/alloc.h"

#include <string.h>

#define RUN_LOOP_MODE CFSTR("RIDE51Gamepads")
#define HID_BUTTONS 12
#define HID_AXES 6

typedef enum SlotKind { SLOT_FREE, SLOT_CONTROLLER, SLOT_HID } SlotKind;

/* HID's axes (Generic Desktop usages) and where they go; the right stick is Z and Rz on most
 * pads, Rx and Ry on others: Rx, Ry only when there is no Z. */
static const struct {
    uint32_t usage;
    int      axis;   /* a PlatGamepadAxis */
} HID_AXIS_USAGES[HID_AXES] = {
    { kHIDUsage_GD_X, PLAT_GAMEPAD_AXIS_LEFT_X },   { kHIDUsage_GD_Y, PLAT_GAMEPAD_AXIS_LEFT_Y },
    { kHIDUsage_GD_Z, PLAT_GAMEPAD_AXIS_RIGHT_X },  { kHIDUsage_GD_Rz, PLAT_GAMEPAD_AXIS_RIGHT_Y },
    { kHIDUsage_GD_Rx, PLAT_GAMEPAD_AXIS_RIGHT_X }, { kHIDUsage_GD_Ry, PLAT_GAMEPAD_AXIS_RIGHT_Y },
};

/* HID's buttons 1, 2... in order (a DirectInput pad's usual places, as WinMM's). */
static const PlatGamepadControl HID_BUTTON_CONTROLS[HID_BUTTONS] = {
    PLAT_GAMEPAD_SOUTH,        PLAT_GAMEPAD_EAST,          PLAT_GAMEPAD_WEST,
    PLAT_GAMEPAD_NORTH,        PLAT_GAMEPAD_LEFT_SHOULDER, PLAT_GAMEPAD_RIGHT_SHOULDER,
    PLAT_GAMEPAD_LEFT_TRIGGER, PLAT_GAMEPAD_RIGHT_TRIGGER, PLAT_GAMEPAD_BACK,
    PLAT_GAMEPAD_START,        PLAT_GAMEPAD_LEFT_STICK,    PLAT_GAMEPAD_RIGHT_STICK,
};

/* The hat's eight directions from up, clockwise, as D-pad bits. */
#define BIT(c) (1u << PLAT_GAMEPAD_##c)
static const uint32_t HAT[8] = {
    BIT(DPAD_UP),                    BIT(DPAD_UP) | BIT(DPAD_RIGHT),
    BIT(DPAD_RIGHT),                 BIT(DPAD_DOWN) | BIT(DPAD_RIGHT),
    BIT(DPAD_DOWN),                  BIT(DPAD_DOWN) | BIT(DPAD_LEFT),
    BIT(DPAD_LEFT),                  BIT(DPAD_UP) | BIT(DPAD_LEFT),
};
#undef BIT

typedef struct Slot {
    SlotKind         kind;
    GCController    *controller;            /* SLOT_CONTROLLER's, retained */
    IOHIDDeviceRef   device;                /* SLOT_HID's, retained */
    IOHIDElementRef  buttons[HID_BUTTONS];  /* SLOT_HID's elements, NULL: none */
    IOHIDElementRef  axes[HID_AXES];
    IOHIDElementRef  hat;
    char             name[64];
} Slot;

struct PlatGamepads {
    Slot            slots[PLAT_GAMEPAD_MAX];
    IOHIDManagerRef manager;       /* NULL: no HID */
    CFRunLoopRef    loop;          /* the run loop it is scheduled in (the opener's), retained */
    bool            controllers;   /* GameController's pads used (macOS 11 and later) */
};

/* GameController's +supportsHIDDevice: (macOS 11), or NO. */
static BOOL controller_supports(IOHIDDeviceRef device)
{
    SEL sel = @selector(supportsHIDDevice:);
    if (![GCController respondsToSelector:sel]) {
        return NO;
    }
    return ((BOOL(*)(id, SEL, IOHIDDeviceRef))objc_msgSend)([GCController class], sel, device);
}

static void free_slot(Slot *s)
{
    if (s->controller != nil) {
        [s->controller release];
    }
    if (s->device != NULL) {
        CFRelease(s->device);
    }
    memset(s, 0, sizeof *s);
}

static Slot *free_slot_of(PlatGamepads *pads)
{
    size_t i;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        if (pads->slots[i].kind == SLOT_FREE) {
            return &pads->slots[i];
        }
    }
    return NULL;
}

static void copy_name(char *out, size_t size, NSString *name)
{
    out[0] = '\0';
    if (name != nil) {
        strncpy(out, [name UTF8String], size - 1);
        out[size - 1] = '\0';
    }
}

/* ---- GameController ---- */

static bool has_controller(const PlatGamepads *pads, GCController *c)
{
    size_t i;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        if (pads->slots[i].kind == SLOT_CONTROLLER && pads->slots[i].controller == c) {
            return true;
        }
    }
    return false;
}

/* The controllers connected now into slots, those gone out. */
static void update_controllers(PlatGamepads *pads)
{
    NSArray<GCController *> *list = [GCController controllers];
    size_t i;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        Slot *s = &pads->slots[i];
        if (s->kind == SLOT_CONTROLLER && ![list containsObject:s->controller]) {
            free_slot(s);
        }
    }
    for (GCController *c in list) {
        Slot *s;
        if (c.extendedGamepad == nil || has_controller(pads, c) ||
            (s = free_slot_of(pads)) == NULL) {
            continue;
        }
        s->kind = SLOT_CONTROLLER;
        s->controller = [c retain];
        copy_name(s->name, sizeof s->name, c.vendorName);
    }
}

static int16_t stick(float v)
{
    return (int16_t)(v * PLAT_GAMEPAD_AXIS_MAX);
}

/* An extended gamepad's buttons by their properties' names (those of macOS 11 asked for
 * by name) and their controls. */
static const struct {
    const char        *property;
    PlatGamepadControl control;
} CONTROLLER_BUTTONS[] = {
    { "buttonA", PLAT_GAMEPAD_SOUTH },
    { "buttonB", PLAT_GAMEPAD_EAST },
    { "buttonX", PLAT_GAMEPAD_WEST },
    { "buttonY", PLAT_GAMEPAD_NORTH },
    { "leftShoulder", PLAT_GAMEPAD_LEFT_SHOULDER },
    { "rightShoulder", PLAT_GAMEPAD_RIGHT_SHOULDER },
    { "buttonOptions", PLAT_GAMEPAD_BACK },
    { "buttonHome", PLAT_GAMEPAD_GUIDE },
    { "buttonMenu", PLAT_GAMEPAD_START },
    { "leftThumbstickButton", PLAT_GAMEPAD_LEFT_STICK },
    { "rightThumbstickButton", PLAT_GAMEPAD_RIGHT_STICK },
};

static void read_controller(const Slot *s, PlatGamepadState *out)
{
    GCExtendedGamepad *g = s->controller.extendedGamepad;
    const struct {
        GCControllerButtonInput *button;
        PlatGamepadControl       control;
    } dpad[4] = {
        { g.dpad.up, PLAT_GAMEPAD_DPAD_UP },
        { g.dpad.down, PLAT_GAMEPAD_DPAD_DOWN },
        { g.dpad.left, PLAT_GAMEPAD_DPAD_LEFT },
        { g.dpad.right, PLAT_GAMEPAD_DPAD_RIGHT },
    };
    size_t i;
    if (g == nil) {
        return;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(CONTROLLER_BUTTONS); i++) {
        SEL sel = sel_registerName(CONTROLLER_BUTTONS[i].property);
        GCControllerButtonInput *b;
        if (![g respondsToSelector:sel]) {
            continue;
        }
        b = ((GCControllerButtonInput * (*)(id, SEL)) objc_msgSend)(g, sel);
        if (b != nil && b.pressed) {
            out->held |= 1u << CONTROLLER_BUTTONS[i].control;
        }
    }
    for (i = 0; i < 4; i++) {
        if (dpad[i].button.pressed) {
            out->held |= 1u << dpad[i].control;
        }
    }
    out->axes[PLAT_GAMEPAD_AXIS_LEFT_X] = stick(g.leftThumbstick.xAxis.value);
    out->axes[PLAT_GAMEPAD_AXIS_LEFT_Y] = stick(-g.leftThumbstick.yAxis.value);   /* up: - */
    out->axes[PLAT_GAMEPAD_AXIS_RIGHT_X] = stick(g.rightThumbstick.xAxis.value);
    out->axes[PLAT_GAMEPAD_AXIS_RIGHT_Y] = stick(-g.rightThumbstick.yAxis.value);
    out->axes[PLAT_GAMEPAD_AXIS_LEFT_TRIGGER] = stick(g.leftTrigger.value);
    out->axes[PLAT_GAMEPAD_AXIS_RIGHT_TRIGGER] = stick(g.rightTrigger.value);
}

/* ---- HID ---- */

/* The device's buttons, axes and hat into `s`. */
static void find_elements(Slot *s)
{
    CFArrayRef elements = IOHIDDeviceCopyMatchingElements(s->device, NULL, kIOHIDOptionsTypeNone);
    bool has_z = false;
    CFIndex i, n;
    size_t k;
    if (elements == NULL) {
        return;
    }
    n = CFArrayGetCount(elements);
    for (i = 0; i < n; i++) {
        IOHIDElementRef e = (IOHIDElementRef)CFArrayGetValueAtIndex(elements, i);
        uint32_t page = IOHIDElementGetUsagePage(e), usage = IOHIDElementGetUsage(e);
        IOHIDElementType type = IOHIDElementGetType(e);
        if (type != kIOHIDElementTypeInput_Button && type != kIOHIDElementTypeInput_Misc &&
            type != kIOHIDElementTypeInput_Axis) {
            continue;
        }
        if (page == kHIDPage_Button && usage >= 1 && usage <= HID_BUTTONS) {
            if (s->buttons[usage - 1] == NULL) {
                s->buttons[usage - 1] = e;
            }
        } else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Hatswitch) {
            s->hat = e;
        } else if (page == kHIDPage_GenericDesktop) {
            for (k = 0; k < HID_AXES; k++) {
                if (HID_AXIS_USAGES[k].usage == usage && s->axes[k] == NULL) {
                    s->axes[k] = e;
                    has_z = has_z || usage == kHIDUsage_GD_Z;
                }
            }
        }
    }
    if (has_z) {   /* Z and Rz the right stick: Rx and Ry left out */
        s->axes[4] = NULL;
        s->axes[5] = NULL;
    }
    CFRelease(elements);
}

static bool has_device(const PlatGamepads *pads, IOHIDDeviceRef device)
{
    size_t i;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        if (pads->slots[i].kind == SLOT_HID && pads->slots[i].device == device) {
            return true;
        }
    }
    return false;
}

static void device_added(void *context, IOReturn result, void *sender, IOHIDDeviceRef device)
{
    PlatGamepads *pads = (PlatGamepads *)context;
    CFTypeRef product;
    Slot *s;
    (void)result;
    (void)sender;
    if (has_device(pads, device)) {
        return;
    }
    if (pads->controllers && controller_supports(device)) {
        return;   /* GameController's */
    }
    s = free_slot_of(pads);
    if (s == NULL) {
        return;
    }
    s->kind = SLOT_HID;
    s->device = (IOHIDDeviceRef)CFRetain(device);
    product = IOHIDDeviceGetProperty(device, CFSTR(kIOHIDProductKey));
    if (product != NULL && CFGetTypeID(product) == CFStringGetTypeID()) {
        copy_name(s->name, sizeof s->name, (NSString *)product);
    }
    find_elements(s);
}

static void device_removed(void *context, IOReturn result, void *sender, IOHIDDeviceRef device)
{
    PlatGamepads *pads = (PlatGamepads *)context;
    size_t i;
    (void)result;
    (void)sender;
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        if (pads->slots[i].kind == SLOT_HID && pads->slots[i].device == device) {
            free_slot(&pads->slots[i]);
        }
    }
}

/* A matching dictionary for Generic Desktop's `usage`. */
static CFDictionaryRef matching(uint32_t usage)
{
    int32_t page = kHIDPage_GenericDesktop, use = (int32_t)usage;
    CFNumberRef p = CFNumberCreate(NULL, kCFNumberSInt32Type, &page);
    CFNumberRef u = CFNumberCreate(NULL, kCFNumberSInt32Type, &use);
    const void *keys[2] = { CFSTR(kIOHIDDeviceUsagePageKey), CFSTR(kIOHIDDeviceUsageKey) };
    const void *values[2] = { p, u };
    CFDictionaryRef d = CFDictionaryCreate(NULL, keys, values, 2, &kCFTypeDictionaryKeyCallBacks,
                                           &kCFTypeDictionaryValueCallBacks);
    CFRelease(p);
    CFRelease(u);
    return d;
}

static IOHIDManagerRef open_manager(PlatGamepads *pads)
{
    static const uint32_t USAGES[3] = { kHIDUsage_GD_Joystick, kHIDUsage_GD_GamePad,
                                        kHIDUsage_GD_MultiAxisController };
    IOHIDManagerRef m = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    CFMutableArrayRef list;
    size_t i;
    if (m == NULL) {
        return NULL;
    }
    list = CFArrayCreateMutable(NULL, 3, &kCFTypeArrayCallBacks);
    for (i = 0; i < 3; i++) {
        CFDictionaryRef d = matching(USAGES[i]);
        CFArrayAppendValue(list, d);
        CFRelease(d);
    }
    IOHIDManagerSetDeviceMatchingMultiple(m, list);
    CFRelease(list);
    IOHIDManagerRegisterDeviceMatchingCallback(m, device_added, pads);
    IOHIDManagerRegisterDeviceRemovalCallback(m, device_removed, pads);
    IOHIDManagerScheduleWithRunLoop(m, CFRunLoopGetCurrent(), RUN_LOOP_MODE);
    if (IOHIDManagerOpen(m, kIOHIDOptionsTypeNone) != kIOReturnSuccess) {
        IOHIDManagerUnscheduleFromRunLoop(m, CFRunLoopGetCurrent(), RUN_LOOP_MODE);
        CFRelease(m);
        return NULL;
    }
    pads->loop = (CFRunLoopRef)CFRetain(CFRunLoopGetCurrent());
    return m;
}

/* An element's value now (false: none, or it could not be read). */
static bool element_value(const Slot *s, IOHIDElementRef e, CFIndex *out)
{
    IOHIDValueRef v = NULL;
    if (e == NULL || IOHIDDeviceGetValue(s->device, e, &v) != kIOReturnSuccess || v == NULL) {
        return false;
    }
    *out = IOHIDValueGetIntegerValue(v);
    return true;
}

static int16_t scale(CFIndex value, CFIndex min, CFIndex max)
{
    long span = (long)max - (long)min, v;
    if (span <= 0) {
        return 0;
    }
    v = (((long)value - (long)min) * 2 * PLAT_GAMEPAD_AXIS_MAX) / span - PLAT_GAMEPAD_AXIS_MAX;
    return (int16_t)(v < -PLAT_GAMEPAD_AXIS_MAX  ? -PLAT_GAMEPAD_AXIS_MAX
                     : v > PLAT_GAMEPAD_AXIS_MAX ? PLAT_GAMEPAD_AXIS_MAX
                                                 : v);
}

static void read_device(const Slot *s, PlatGamepadState *out)
{
    CFIndex v;
    size_t i;
    for (i = 0; i < HID_BUTTONS; i++) {
        if (element_value(s, s->buttons[i], &v) && v != 0) {
            out->held |= 1u << HID_BUTTON_CONTROLS[i];
        }
    }
    for (i = 0; i < HID_AXES; i++) {
        if (element_value(s, s->axes[i], &v)) {
            out->axes[HID_AXIS_USAGES[i].axis] =
                scale(v, IOHIDElementGetLogicalMin(s->axes[i]),
                      IOHIDElementGetLogicalMax(s->axes[i]));
        }
    }
    if (element_value(s, s->hat, &v)) {   /* past its range: centered */
        CFIndex at = v - IOHIDElementGetLogicalMin(s->hat);
        CFIndex count = IOHIDElementGetLogicalMax(s->hat) - IOHIDElementGetLogicalMin(s->hat) + 1;
        if (at >= 0 && at < count && count > 0) {
            out->held |= HAT[(at * 8 / count) & 7];   /* 4 ways: every other */
        }
    }
}

/* ---- plat/gamepad.h ---- */

PlatGamepads *plat_gamepads_open(void)
{
    PlatGamepads *pads = CORE_NEW(PlatGamepads);
    if (pads == NULL) {
        return NULL;
    }
    pads->controllers = [GCController respondsToSelector:@selector(supportsHIDDevice:)];
    if ([GCController respondsToSelector:@selector(setShouldMonitorBackgroundEvents:)]) {
        ((void (*)(id, SEL, BOOL))objc_msgSend)([GCController class],
                                                @selector(setShouldMonitorBackgroundEvents:), YES);
    }
    pads->manager = open_manager(pads);
    return pads;
}

void plat_gamepads_close(PlatGamepads *pads)
{
    size_t i;
    if (pads == NULL) {
        return;
    }
    if (pads->manager != NULL) {
        /* its own run loop: another thread may close what one opened (the IDE's screen
         * opens on the machine's thread) */
        IOHIDManagerUnscheduleFromRunLoop(pads->manager, pads->loop, RUN_LOOP_MODE);
        IOHIDManagerClose(pads->manager, kIOHIDOptionsTypeNone);
        CFRelease(pads->manager);
        CFRelease(pads->loop);
    }
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        free_slot(&pads->slots[i]);
    }
    core_free(pads);
}

void plat_gamepads_poll(PlatGamepads *pads, PlatGamepadState out[PLAT_GAMEPAD_MAX])
{
    size_t i;
    @autoreleasepool {
        if (pads->manager != NULL) {   /* the devices that came and went */
            while (CFRunLoopRunInMode(RUN_LOOP_MODE, 0, true) == kCFRunLoopRunHandledSource) {
            }
        }
        if (pads->controllers) {
            update_controllers(pads);
        }
        for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
            const Slot *s = &pads->slots[i];
            PlatGamepadState *state = &out[i];
            memset(state, 0, sizeof *state);
            if (s->kind == SLOT_FREE) {
                continue;
            }
            state->connected = true;
            if (s->kind == SLOT_HID) {
                read_device(s, state);
            } else {
                read_controller(s, state);
            }
            memcpy(state->name, s->name, sizeof state->name);
            plat_gamepad_derive(state);
        }
    }
}
