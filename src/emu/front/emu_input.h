/*
 * emu/front/emu_input.h - The machine's controllers as the user binds them (D-112): host keys
 * and gamepads into a pad's, a joystick's or a console's buttons.
 *
 * The emulator names its controllers (EmuController: "Pad 1" and its buttons "Up"...) with
 * each button's mappings by default; each button has EMU_INPUT_MAPPINGS mappings, each a
 * host key (by position, plat's scancode) or a control of a gamepad (its slot and control),
 * and is held while any of them is (Mesen's model). What a controller holds goes to the
 * emulator (EmuInputSetFn) whenever it changes, and whenever a gamepad's stick moves or a
 * gamepad comes or goes: an analog one (the PC's joysticks) also reads a pair of buttons as
 * an axis (emu_input_axis: a stick's position, a key's end) and whether it is there at all
 * (emu_input_connected).
 *
 * A key mapped in an enabled controller is the controller's: emu_input_key says so, and the
 * emulator does not give it to the machine's keyboard. A controller disabled (the Kempston
 * without its interface) holds nothing and takes no key.
 *
 * The mappings are kept in config/<program>/input.json (D-029), read when made; one a file
 * does not name is the emulator's own. emu_input_poll reads the gamepads (plat/gamepad.h);
 * the window and the IDE's screen call it at each turn.
 *
 * Ownership: the controllers' table is the emulator's (static); the object is the caller's
 * (emu_input_destroy). Thread-safety: the thread that runs the machine only.
 */
#ifndef EMU_FRONT_EMU_INPUT_H
#define EMU_FRONT_EMU_INPUT_H

#include "core/status.h"
#include "core/str.h"
#include "plat/gamepad.h"
#include "plat/keys.h"

CORE_EXTERN_C_BEGIN

#define EMU_INPUT_MAPPINGS 3    /* a button's */
#define EMU_INPUT_BUTTONS  12   /* a controller's, at most */

typedef enum EmuMappingKind {
    EMU_MAPPING_NONE,
    EMU_MAPPING_KEY,       /* code: a PlatScancode */
    EMU_MAPPING_GAMEPAD    /* gamepad: its slot; code: a PlatGamepadControl */
} EmuMappingKind;

typedef struct EmuMapping {
    uint8_t kind;
    uint8_t gamepad;
    uint8_t code;
} EmuMapping;

/* A mapping in a table: a key, a gamepad's control (its slot from 0), none. */
#define EMU_KEY(scancode)       { EMU_MAPPING_KEY, 0, PLAT_SCANCODE_##scancode }
#define EMU_PAD(slot, control)  { EMU_MAPPING_GAMEPAD, (slot), PLAT_GAMEPAD_##control }
#define EMU_NONE                { EMU_MAPPING_NONE, 0, 0 }

typedef struct EmuInputButton {
    const char *id;        /* how input.json names it ("up") */
    const char *label;     /* how the user reads it ("Up") */
    EmuMapping  defaults[EMU_INPUT_MAPPINGS];
} EmuInputButton;

typedef struct EmuController {
    const char           *id;      /* "pad1" */
    const char           *label;   /* "Pad 1" */
    const EmuInputButton *buttons; /* bit i of what it holds is buttons[i] */
    int                   count;   /* at most EMU_INPUT_BUTTONS */
} EmuController;

/* What controller `controller` (its index) holds now: a bit a button. */
typedef void (*EmuInputSetFn)(void *user, int controller, uint32_t held);

typedef struct EmuInput EmuInput;

/* The controllers of `program` ("ride-sms") with their mappings of its input.json (none, or
 * one that cannot be read: the defaults, why on stderr), every one enabled, nothing held;
 * `set` told of every change. Gamepads are opened at the first poll. */
EmuInput *emu_input_create(const char *program, const EmuController *controllers, int count,
                           EmuInputSetFn set, void *user);
void      emu_input_destroy(EmuInput *input);

int                  emu_input_count(const EmuInput *input);
const EmuController *emu_input_controller(const EmuInput *input, int controller);

/* A host key pressed or released; true if a controller took it. */
bool emu_input_key(EmuInput *input, unsigned scancode, bool down);

/* Every key released (the window lost the keyboard). */
void emu_input_release_keys(EmuInput *input);

/* The gamepads read (plat_gamepads_poll) and their controls given to the controllers. */
void emu_input_poll(EmuInput *input);

/* The gamepads as `pads` says (emu_input_poll's step; tests give their own). */
void emu_input_set_gamepads(EmuInput *input, const PlatGamepadState pads[PLAT_GAMEPAD_MAX]);

/* A controller enabled or not (off: it holds nothing and takes no key). */
void emu_input_enable(EmuInput *input, int controller, bool on);

/* A controller's keys its or not (off: its gamepads still are; its keys the keyboard's, an
 * MSX's arrows without its Joystick option). Default: on. */
void emu_input_enable_keys(EmuInput *input, int controller, bool on);

/* What a controller holds (EmuInputSetFn's bits). */
uint32_t emu_input_held(const EmuInput *input, int controller);

/* Whether a controller is there for the machine: enabled, with a key mapped (its keys its) or
 * a gamepad mapped that is connected. */
bool emu_input_connected(const EmuInput *input, int controller);

/* Buttons `less` and `more` of a controller as an axis, -32767..32767: a stick's direction
 * mapped there gives where the stick is (any amount that way), a key or another control
 * the end. */
int emu_input_axis(const EmuInput *input, int controller, int less, int more);

/* ---- The mappings (Options ▸ Input...) ------------------------------------------- */

EmuMapping emu_input_mapping(const EmuInput *input, int controller, int button, int slot);
void       emu_input_set_mapping(EmuInput *input, int controller, int button, int slot,
                                 EmuMapping mapping);
/* A controller's mappings back to the emulator's own. */
void       emu_input_reset(EmuInput *input, int controller);

/* A mapping as the user reads it ("Up", "Gamepad 1: A", "" none). */
void emu_mapping_describe(EmuMapping mapping, CoreStrBuf *out);

/* A gamepad control pressed since the last call (a press seen by the polls between), into
 * `out`; false: none. The capture of Options ▸ Input... */
bool emu_input_take_press(EmuInput *input, EmuMapping *out);

/* The mappings written to config/<program>/input.json. */
CoreStatus emu_input_save(const EmuInput *input, CoreError *err);

/* Where the mappings are kept (config/<program>/input.json from emu_input_create; tests give
 * their own), and the mappings read from there: those it names, the others the emulator's
 * own (no file: all of them); false with why in `err` (unreadable or invalid: the
 * defaults). */
void emu_input_set_path(EmuInput *input, const char *path);
bool emu_input_load(EmuInput *input, CoreError *err);

CORE_EXTERN_C_END

#endif /* EMU_FRONT_EMU_INPUT_H */
