/*
 * plat/gamepad.h - Gamepads (D-112): the pads connected to the host, read by polling, all in
 * one layout.
 *
 * The layout is a modern pad's (SDL's names): four face buttons by their place (south,
 * east, west, north: an Xbox pad's A, B, X, Y), the shoulders and triggers, Back, Guide and
 * Start, the sticks' buttons, the D-pad and two sticks. A pad with fewer controls leaves the
 * others still; one with others (a joystick's extra buttons) gives those it can place. Each
 * stick is also four directions and each trigger a button, held past half their travel, so a
 * digital controller can take them.
 *
 * Up to PLAT_GAMEPAD_MAX pads, each in a slot from when it is connected until it is
 * disconnected (the first free one); a pad connected while running is seen at a later
 * poll. Linux: evdev (/dev/input/event*, readable by the user at the seat); Windows: XInput
 * and, for the pads that are not XInput ones, WinMM's joysticks; macOS: GameController (from
 * macOS 11) and, for the others, IOKit's HID joysticks and gamepads.
 *
 * Ownership: plat_gamepads_open's object is the caller's (plat_gamepads_close). Thread-safety:
 * one thread at a time.
 */
#ifndef PLAT_GAMEPAD_H
#define PLAT_GAMEPAD_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define PLAT_GAMEPAD_MAX 4

/* ENTRY(name, id, label): the controls, digital, one bit each; `id` is how a file names it,
 * `label` how the user reads it (Xbox's names; LS and RS the sticks: pressed, or a way). */
#define PLAT_GAMEPAD_CONTROL_LIST(ENTRY)                                                           \
    ENTRY(SOUTH, "south", "A")                                                                     \
    ENTRY(EAST, "east", "B")                                                                       \
    ENTRY(WEST, "west", "X")                                                                       \
    ENTRY(NORTH, "north", "Y")                                                                     \
    ENTRY(LEFT_SHOULDER, "leftshoulder", "LB")                                                     \
    ENTRY(RIGHT_SHOULDER, "rightshoulder", "RB")                                                   \
    ENTRY(LEFT_TRIGGER, "lefttrigger", "LT")                                                       \
    ENTRY(RIGHT_TRIGGER, "righttrigger", "RT")                                                     \
    ENTRY(BACK, "back", "Back")                                                                    \
    ENTRY(GUIDE, "guide", "Guide")                                                                 \
    ENTRY(START, "start", "Start")                                                                 \
    ENTRY(LEFT_STICK, "leftstick", "LS")                                                           \
    ENTRY(RIGHT_STICK, "rightstick", "RS")                                                         \
    ENTRY(DPAD_UP, "dpup", "D-pad \xE2\x86\x91")                                                   \
    ENTRY(DPAD_DOWN, "dpdown", "D-pad \xE2\x86\x93")                                               \
    ENTRY(DPAD_LEFT, "dpleft", "D-pad \xE2\x86\x90")                                               \
    ENTRY(DPAD_RIGHT, "dpright", "D-pad \xE2\x86\x92")                                             \
    ENTRY(LEFT_UP, "leftup", "LS \xE2\x86\x91")                                                    \
    ENTRY(LEFT_DOWN, "leftdown", "LS \xE2\x86\x93")                                                \
    ENTRY(LEFT_LEFT, "leftleft", "LS \xE2\x86\x90")                                                \
    ENTRY(LEFT_RIGHT, "leftright", "LS \xE2\x86\x92")                                              \
    ENTRY(RIGHT_UP, "rightup", "RS \xE2\x86\x91")                                                  \
    ENTRY(RIGHT_DOWN, "rightdown", "RS \xE2\x86\x93")                                              \
    ENTRY(RIGHT_LEFT, "rightleft", "RS \xE2\x86\x90")                                              \
    ENTRY(RIGHT_RIGHT, "rightright", "RS \xE2\x86\x92")

typedef enum PlatGamepadControl {
#define PLAT_GAMEPAD_CONTROL_ENUM(name, id, label) PLAT_GAMEPAD_##name,
    PLAT_GAMEPAD_CONTROL_LIST(PLAT_GAMEPAD_CONTROL_ENUM)
#undef PLAT_GAMEPAD_CONTROL_ENUM
    PLAT_GAMEPAD_CONTROL_COUNT
} PlatGamepadControl;

/* The analog ones: the sticks from -32767 (left, up) to 32767 (right, down), the triggers
 * from 0 to 32767. */
typedef enum PlatGamepadAxis {
    PLAT_GAMEPAD_AXIS_LEFT_X,
    PLAT_GAMEPAD_AXIS_LEFT_Y,
    PLAT_GAMEPAD_AXIS_RIGHT_X,
    PLAT_GAMEPAD_AXIS_RIGHT_Y,
    PLAT_GAMEPAD_AXIS_LEFT_TRIGGER,
    PLAT_GAMEPAD_AXIS_RIGHT_TRIGGER,
    PLAT_GAMEPAD_AXIS_COUNT
} PlatGamepadAxis;

#define PLAT_GAMEPAD_AXIS_MAX 32767

/* A slot: its pad, if one is connected. */
typedef struct PlatGamepadState {
    bool     connected;
    uint32_t held;                          /* a bit per PlatGamepadControl */
    int16_t  axes[PLAT_GAMEPAD_AXIS_COUNT];
    char     name[64];                      /* the device's, UTF-8; "" unknown */
} PlatGamepadState;

typedef struct PlatGamepads PlatGamepads;

/* The host's pads (none is fine: the slots stay empty). NULL only out of memory. */
PlatGamepads *plat_gamepads_open(void);
void          plat_gamepads_close(PlatGamepads *pads);

/* Reads what changed since the last poll (connections too) into the slots. */
void plat_gamepads_poll(PlatGamepads *pads, PlatGamepadState out[PLAT_GAMEPAD_MAX]);

/* A control's id ("south") and label ("A"); its control from an id (false: none). */
const char *plat_gamepad_control_id(PlatGamepadControl control);
const char *plat_gamepad_control_label(PlatGamepadControl control);
bool        plat_gamepad_control_from_id(const char *id, PlatGamepadControl *out);

/* The directions of the sticks and the triggers' buttons added to `state->held` from its
 * axes, those past half their travel (the backends' last step, on the buttons they read). */
void plat_gamepad_derive(PlatGamepadState *state);

CORE_EXTERN_C_END

#endif /* PLAT_GAMEPAD_H */
