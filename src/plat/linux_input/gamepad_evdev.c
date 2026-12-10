/*
 * Gamepads on Linux (plat/gamepad.h): evdev. The devices of /dev/input/event* that have a
 * gamepad's or a joystick's buttons, opened when they appear (inotify on /dev/input: udev
 * creates the node, then gives the user access: both are watched) and read without
 * blocking at each poll; a device that is gone (ENODEV) frees its slot.
 *
 * The kernel names a gamepad's buttons by their place (BTN_SOUTH...: its gamepad API), but
 * the Xbox's drivers (xpad, xone) by their letters, and BTN_X is BTN_NORTH: X (at the left)
 * and Y (at the top) are put back in their places for them. A joystick's (BTN_TRIGGER...)
 * are put in the layout by their order, as SDL does for the devices it does not know. Axes
 * are scaled from the range the device gives.
 */
#define _DEFAULT_SOURCE

#include "plat/gamepad.h"

#include "core/alloc.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

#define INPUT_DIR "/dev/input"

#define BITS_LONG     (sizeof(unsigned long) * 8)
#define BITS_ARRAY(n) (((n) + BITS_LONG - 1) / BITS_LONG)

/* A button's code and its control. */
typedef struct ButtonMap {
    uint16_t           code;
    PlatGamepadControl control;
} ButtonMap;

static const ButtonMap BUTTONS[] = {
    { BTN_SOUTH, PLAT_GAMEPAD_SOUTH },        { BTN_EAST, PLAT_GAMEPAD_EAST },
    { BTN_WEST, PLAT_GAMEPAD_WEST },          { BTN_NORTH, PLAT_GAMEPAD_NORTH },
    { BTN_TL, PLAT_GAMEPAD_LEFT_SHOULDER },   { BTN_TR, PLAT_GAMEPAD_RIGHT_SHOULDER },
    { BTN_TL2, PLAT_GAMEPAD_LEFT_TRIGGER },   { BTN_TR2, PLAT_GAMEPAD_RIGHT_TRIGGER },
    { BTN_SELECT, PLAT_GAMEPAD_BACK },        { BTN_START, PLAT_GAMEPAD_START },
    { BTN_MODE, PLAT_GAMEPAD_GUIDE },         { BTN_THUMBL, PLAT_GAMEPAD_LEFT_STICK },
    { BTN_THUMBR, PLAT_GAMEPAD_RIGHT_STICK }, { BTN_DPAD_UP, PLAT_GAMEPAD_DPAD_UP },
    { BTN_DPAD_DOWN, PLAT_GAMEPAD_DPAD_DOWN }, { BTN_DPAD_LEFT, PLAT_GAMEPAD_DPAD_LEFT },
    { BTN_DPAD_RIGHT, PLAT_GAMEPAD_DPAD_RIGHT },
    /* a joystick's, by their order */
    { BTN_TRIGGER, PLAT_GAMEPAD_SOUTH },      { BTN_THUMB, PLAT_GAMEPAD_EAST },
    { BTN_THUMB2, PLAT_GAMEPAD_WEST },        { BTN_TOP, PLAT_GAMEPAD_NORTH },
    { BTN_TOP2, PLAT_GAMEPAD_LEFT_SHOULDER }, { BTN_PINKIE, PLAT_GAMEPAD_RIGHT_SHOULDER },
    { BTN_BASE, PLAT_GAMEPAD_LEFT_TRIGGER },  { BTN_BASE2, PLAT_GAMEPAD_RIGHT_TRIGGER },
    { BTN_BASE3, PLAT_GAMEPAD_BACK },         { BTN_BASE4, PLAT_GAMEPAD_START },
    { BTN_BASE5, PLAT_GAMEPAD_LEFT_STICK },   { BTN_BASE6, PLAT_GAMEPAD_RIGHT_STICK },
};

/* An absolute axis's code and the axis it is; a hat's are the D-pad (AXIS_HAT_X, _Y). */
enum { AXIS_NONE = -1, AXIS_HAT_X = -2, AXIS_HAT_Y = -3 };

typedef struct AxisMap {
    uint16_t code;
    int      gamepad;    /* a PlatGamepadAxis, or AXIS_HAT_ */
    int      joystick;   /* the same, for a joystick (its Z and RZ a second stick) */
} AxisMap;

static const AxisMap AXES[] = {
    { ABS_X, PLAT_GAMEPAD_AXIS_LEFT_X, PLAT_GAMEPAD_AXIS_LEFT_X },
    { ABS_Y, PLAT_GAMEPAD_AXIS_LEFT_Y, PLAT_GAMEPAD_AXIS_LEFT_Y },
    { ABS_RX, PLAT_GAMEPAD_AXIS_RIGHT_X, PLAT_GAMEPAD_AXIS_RIGHT_X },
    { ABS_RY, PLAT_GAMEPAD_AXIS_RIGHT_Y, PLAT_GAMEPAD_AXIS_RIGHT_Y },
    { ABS_Z, PLAT_GAMEPAD_AXIS_LEFT_TRIGGER, PLAT_GAMEPAD_AXIS_RIGHT_X },
    { ABS_RZ, PLAT_GAMEPAD_AXIS_RIGHT_TRIGGER, PLAT_GAMEPAD_AXIS_RIGHT_Y },
    { ABS_BRAKE, PLAT_GAMEPAD_AXIS_LEFT_TRIGGER, PLAT_GAMEPAD_AXIS_LEFT_TRIGGER },
    { ABS_GAS, PLAT_GAMEPAD_AXIS_RIGHT_TRIGGER, PLAT_GAMEPAD_AXIS_RIGHT_TRIGGER },
    { ABS_HAT0X, AXIS_HAT_X, AXIS_HAT_X },
    { ABS_HAT0Y, AXIS_HAT_Y, AXIS_HAT_Y },
};

typedef struct Device {
    int      fd;            /* -1: the slot is free */
    dev_t    rdev;          /* which device it is (a node seen twice is opened once) */
    uint32_t buttons;       /* the buttons' controls held */
    uint32_t hat;           /* the D-pad's from the hat */
    int16_t  axes[PLAT_GAMEPAD_AXIS_COUNT];
    int      axis_of[CORE_ARRAY_COUNT(AXES)];   /* AXES[i]'s axis on this device */
    int      min[CORE_ARRAY_COUNT(AXES)];
    int      max[CORE_ARRAY_COUNT(AXES)];
    bool     xy_by_letter;  /* BTN_X is its X (west), BTN_Y its Y (north): an Xbox driver */
    char     name[64];
} Device;

struct PlatGamepads {
    Device slots[PLAT_GAMEPAD_MAX];
    int    watch;           /* inotify's descriptor, or -1 */
    bool   rescan;          /* a node appeared or changed: look again */
};

static bool test_bit(const unsigned long *bits, unsigned bit)
{
    return (bits[bit / BITS_LONG] >> (bit % BITS_LONG)) & 1u;
}

/* `value` of [min, max] as an axis: a stick's -32767..32767, a trigger's 0..32767. */
static int16_t scale(int value, int min, int max, bool trigger)
{
    long span = (long)max - min, v;
    if (span <= 0) {
        return 0;
    }
    if (trigger) {
        v = ((long)value - min) * PLAT_GAMEPAD_AXIS_MAX / span;
    } else {
        v = (((long)value - min) * 2 * PLAT_GAMEPAD_AXIS_MAX) / span - PLAT_GAMEPAD_AXIS_MAX;
    }
    return (int16_t)(v < -PLAT_GAMEPAD_AXIS_MAX  ? -PLAT_GAMEPAD_AXIS_MAX
                     : v > PLAT_GAMEPAD_AXIS_MAX ? PLAT_GAMEPAD_AXIS_MAX
                                                 : v);
}

static bool is_trigger(int axis)
{
    return axis == PLAT_GAMEPAD_AXIS_LEFT_TRIGGER || axis == PLAT_GAMEPAD_AXIS_RIGHT_TRIGGER;
}

static void set_axis(Device *d, size_t i, int value)
{
    int axis = d->axis_of[i];
    if (axis == AXIS_HAT_X || axis == AXIS_HAT_Y) {
        uint32_t less = 1u << (axis == AXIS_HAT_X ? PLAT_GAMEPAD_DPAD_LEFT : PLAT_GAMEPAD_DPAD_UP);
        uint32_t more = 1u << (axis == AXIS_HAT_X ? PLAT_GAMEPAD_DPAD_RIGHT
                                                  : PLAT_GAMEPAD_DPAD_DOWN);
        d->hat &= ~(less | more);
        d->hat |= value < 0 ? less : value > 0 ? more : 0u;
    } else if (axis >= 0) {
        d->axes[axis] = scale(value, d->min[i], d->max[i], is_trigger(axis));
    }
}

static void set_button(Device *d, uint16_t code, bool down)
{
    size_t i;
    if (d->xy_by_letter && (code == BTN_X || code == BTN_Y)) {
        code = code == BTN_X ? BTN_WEST : BTN_NORTH;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(BUTTONS); i++) {
        if (BUTTONS[i].code == code) {
            if (down) {
                d->buttons |= 1u << BUTTONS[i].control;
            } else {
                d->buttons &= ~(1u << BUTTONS[i].control);
            }
            return;
        }
    }
}

static void close_device(Device *d)
{
    if (d->fd >= 0) {
        close(d->fd);
    }
    memset(d, 0, sizeof *d);
    d->fd = -1;
}

/* Whether the device's driver is one of the Xbox's, which name X and Y by their letters
 * (sysfs: the input device's parent's driver). */
static bool xbox_driver(dev_t rdev)
{
    static const char *const DRIVERS[] = { "xpad", "xone-gip-gamepad" };
    char path[96], target[256];
    const char *name;
    ssize_t n;
    size_t i;
    snprintf(path, sizeof path, "/sys/dev/char/%u:%u/device/device/driver", major(rdev),
             minor(rdev));
    n = readlink(path, target, sizeof target - 1);
    if (n <= 0) {
        return false;
    }
    target[n] = '\0';
    name = strrchr(target, '/');
    name = name != NULL ? name + 1 : target;
    for (i = 0; i < CORE_ARRAY_COUNT(DRIVERS); i++) {
        if (strcmp(name, DRIVERS[i]) == 0) {
            return true;
        }
    }
    return false;
}

/* The device at `path` into the free slot `d`, if it is a pad and not one of the others. */
static void open_device(PlatGamepads *pads, Device *d, const char *path)
{
    unsigned long keys[BITS_ARRAY(KEY_MAX + 1)], abs[BITS_ARRAY(ABS_MAX + 1)];
    unsigned long held[BITS_ARRAY(KEY_MAX + 1)];
    struct stat st;
    bool gamepad, joystick;
    size_t i;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) {
        return;
    }
    memset(keys, 0, sizeof keys);
    memset(abs, 0, sizeof abs);
    if (fstat(fd, &st) != 0 || ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys) < 0) {
        close(fd);
        return;
    }
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        if (pads->slots[i].fd >= 0 && pads->slots[i].rdev == st.st_rdev) {
            close(fd);   /* opened already */
            return;
        }
    }
    gamepad = test_bit(keys, BTN_SOUTH);
    joystick = test_bit(keys, BTN_TRIGGER);
    if (!gamepad && !joystick) {
        close(fd);   /* a keyboard, a mouse, a touchpad... */
        return;
    }
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof abs), abs);
    memset(d, 0, sizeof *d);
    d->fd = fd;
    d->rdev = st.st_rdev;
    d->xy_by_letter = gamepad && xbox_driver(st.st_rdev);
    if (ioctl(fd, EVIOCGNAME(sizeof d->name - 1), d->name) < 0) {
        d->name[0] = '\0';
    }
    for (i = 0; i < CORE_ARRAY_COUNT(AXES); i++) {
        struct input_absinfo info;
        d->axis_of[i] = AXIS_NONE;
        if (test_bit(abs, AXES[i].code) && ioctl(fd, EVIOCGABS(AXES[i].code), &info) == 0) {
            d->axis_of[i] = gamepad ? AXES[i].gamepad : AXES[i].joystick;
            d->min[i] = info.minimum;
            d->max[i] = info.maximum;
            set_axis(d, i, info.value);
        }
    }
    memset(held, 0, sizeof held);
    if (ioctl(fd, EVIOCGKEY(sizeof held), held) >= 0) {   /* held as it is connected */
        for (i = 0; i < CORE_ARRAY_COUNT(BUTTONS); i++) {
            if (test_bit(held, BUTTONS[i].code)) {
                set_button(d, BUTTONS[i].code, true);
            }
        }
    }
}

/* The event nodes of /dev/input not opened yet, into the free slots. */
static void scan(PlatGamepads *pads)
{
    DIR *dir = opendir(INPUT_DIR);
    struct dirent *e;
    if (dir == NULL) {
        return;
    }
    while ((e = readdir(dir)) != NULL) {
        char path[sizeof INPUT_DIR + 256];
        size_t i;
        if (strncmp(e->d_name, "event", 5) != 0) {
            continue;
        }
        for (i = 0; i < PLAT_GAMEPAD_MAX && pads->slots[i].fd >= 0; i++) {
        }
        if (i == PLAT_GAMEPAD_MAX) {
            break;   /* no room */
        }
        snprintf(path, sizeof path, "%s/%s", INPUT_DIR, e->d_name);
        open_device(pads, &pads->slots[i], path);
    }
    closedir(dir);
}

/* Whether inotify saw an event node appear or change since the last look. */
static bool nodes_changed(PlatGamepads *pads)
{
    union {
        struct inotify_event first;   /* aligned as the events */
        char                 bytes[4096];
    } buffer;
    bool changed = false;
    ssize_t n;
    if (pads->watch < 0) {
        return false;
    }
    while ((n = read(pads->watch, buffer.bytes, sizeof buffer.bytes)) > 0) {
        ssize_t at = 0;
        while (at < n) {
            const struct inotify_event *e = (const struct inotify_event *)(buffer.bytes + at);
            if (e->len > 0 && strncmp(e->name, "event", 5) == 0) {
                changed = true;
            }
            at += (ssize_t)(sizeof *e + e->len);
        }
    }
    return changed;
}

/* The events `d` has queued; false when the device is gone. */
static bool read_device(Device *d)
{
    struct input_event events[64];
    ssize_t n;
    while ((n = read(d->fd, events, sizeof events)) > 0) {
        size_t count = (size_t)n / sizeof events[0], k, i;
        for (k = 0; k < count; k++) {
            const struct input_event *e = &events[k];
            if (e->type == EV_KEY) {
                set_button(d, e->code, e->value != 0);
            } else if (e->type == EV_ABS) {
                for (i = 0; i < CORE_ARRAY_COUNT(AXES); i++) {
                    if (AXES[i].code == e->code) {
                        set_axis(d, i, e->value);
                    }
                }
            }
        }
    }
    return n >= 0 || errno == EAGAIN || errno == EINTR;
}

PlatGamepads *plat_gamepads_open(void)
{
    PlatGamepads *pads = CORE_NEW(PlatGamepads);
    size_t i;
    if (pads == NULL) {
        return NULL;
    }
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        pads->slots[i].fd = -1;
    }
    pads->watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (pads->watch >= 0 &&
        inotify_add_watch(pads->watch, INPUT_DIR, IN_CREATE | IN_ATTRIB | IN_MOVED_TO) < 0) {
        close(pads->watch);
        pads->watch = -1;
    }
    pads->rescan = true;
    return pads;
}

void plat_gamepads_close(PlatGamepads *pads)
{
    size_t i;
    if (pads == NULL) {
        return;
    }
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        close_device(&pads->slots[i]);
    }
    if (pads->watch >= 0) {
        close(pads->watch);
    }
    core_free(pads);
}

void plat_gamepads_poll(PlatGamepads *pads, PlatGamepadState out[PLAT_GAMEPAD_MAX])
{
    size_t i;
    if (nodes_changed(pads) || pads->rescan) {
        pads->rescan = false;
        scan(pads);
    }
    for (i = 0; i < PLAT_GAMEPAD_MAX; i++) {
        Device *d = &pads->slots[i];
        PlatGamepadState *s = &out[i];
        if (d->fd >= 0 && !read_device(d)) {
            close_device(d);
        }
        memset(s, 0, sizeof *s);
        if (d->fd < 0) {
            continue;
        }
        s->connected = true;
        s->held = d->buttons | d->hat;
        memcpy(s->axes, d->axes, sizeof s->axes);
        memcpy(s->name, d->name, sizeof s->name);
        plat_gamepad_derive(s);
    }
}
