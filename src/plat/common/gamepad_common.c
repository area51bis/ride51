/*
 * What every system's gamepads share (plat/gamepad.h): the controls' names, and the sticks'
 * and triggers' buttons from their axes.
 */
#include "plat/gamepad.h"

#include <string.h>

static const struct {
    const char *id;
    const char *label;
} CONTROLS[PLAT_GAMEPAD_CONTROL_COUNT] = {
#define PLAT_GAMEPAD_CONTROL_NAME(name, id, label) { id, label },
    PLAT_GAMEPAD_CONTROL_LIST(PLAT_GAMEPAD_CONTROL_NAME)
#undef PLAT_GAMEPAD_CONTROL_NAME
};

/* Past half its travel: held. */
#define HALF (PLAT_GAMEPAD_AXIS_MAX / 2)

/* An axis's two ends as controls: below -HALF the first, above HALF the second (a trigger's
 * first is none). */
static const struct {
    PlatGamepadAxis    axis;
    int                low;    /* a PlatGamepadControl, or -1 */
    PlatGamepadControl high;
} AXIS_CONTROLS[] = {
    { PLAT_GAMEPAD_AXIS_LEFT_X, PLAT_GAMEPAD_LEFT_LEFT, PLAT_GAMEPAD_LEFT_RIGHT },
    { PLAT_GAMEPAD_AXIS_LEFT_Y, PLAT_GAMEPAD_LEFT_UP, PLAT_GAMEPAD_LEFT_DOWN },
    { PLAT_GAMEPAD_AXIS_RIGHT_X, PLAT_GAMEPAD_RIGHT_LEFT, PLAT_GAMEPAD_RIGHT_RIGHT },
    { PLAT_GAMEPAD_AXIS_RIGHT_Y, PLAT_GAMEPAD_RIGHT_UP, PLAT_GAMEPAD_RIGHT_DOWN },
    { PLAT_GAMEPAD_AXIS_LEFT_TRIGGER, -1, PLAT_GAMEPAD_LEFT_TRIGGER },
    { PLAT_GAMEPAD_AXIS_RIGHT_TRIGGER, -1, PLAT_GAMEPAD_RIGHT_TRIGGER },
};

const char *plat_gamepad_control_id(PlatGamepadControl control)
{
    return (unsigned)control < PLAT_GAMEPAD_CONTROL_COUNT ? CONTROLS[control].id : "";
}

const char *plat_gamepad_control_label(PlatGamepadControl control)
{
    return (unsigned)control < PLAT_GAMEPAD_CONTROL_COUNT ? CONTROLS[control].label : "";
}

bool plat_gamepad_control_from_id(const char *id, PlatGamepadControl *out)
{
    int i;
    for (i = 0; i < PLAT_GAMEPAD_CONTROL_COUNT; i++) {
        if (strcmp(CONTROLS[i].id, id) == 0) {
            *out = (PlatGamepadControl)i;
            return true;
        }
    }
    return false;
}

void plat_gamepad_derive(PlatGamepadState *state)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(AXIS_CONTROLS); i++) {
        int v = state->axes[AXIS_CONTROLS[i].axis];
        if (v < -HALF && AXIS_CONTROLS[i].low >= 0) {
            state->held |= 1u << AXIS_CONTROLS[i].low;
        } else if (v > HALF) {
            state->held |= 1u << AXIS_CONTROLS[i].high;
        }
    }
}
