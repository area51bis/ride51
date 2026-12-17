/*
 * apps/ride-atari/app/ride_atari.h - The Atari 8-bit emulator's front end, a
 * library (atariapp) that its program (apps/ride-atari/main.c: the options)
 * links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing and
 * pictures of emu/front) and, unless it runs headless, an EmuWindow
 * (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_ATARI_APP_RIDE_ATARI_H
#define APPS_RIDE_ATARI_APP_RIDE_ATARI_H

#include "emu/atari/atari_color.h"
#include "emu/atari/atari_debug.h"
#include "emu/atari/atari_machine.h"
#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"

CORE_EXTERN_C_BEGIN

/* The settings (D-135; data/emulators/ride-atari.json describes them): the model
 * (--machine), the video standard (--video: pal, ntsc), BASIC (--basic: the XL/XE's, on when
 * the machine starts), fast load (--fast-load), the drive the Disk menu acts on (the window's
 * only), what each joystick port has (--port1, --port2: joystick, paddles). ATARI_SETTING_IDS
 * names them. */
enum {
    ATARI_SET_MACHINE, ATARI_SET_VIDEO, ATARI_SET_BASIC, ATARI_SET_FAST_LOAD, ATARI_SET_DRIVE,
    ATARI_SET_PORT1, ATARI_SET_PORT2, ATARI_SETTING_COUNT
};
#define ATARI_PORTS 2u   /* the ports ride-atari fills: the XL/XE's two (the 800's first two) */
extern const char *const ATARI_SETTING_IDS[ATARI_SETTING_COUNT];

typedef struct Options {
    EmuOptions      common;      /* --headless, --screenshot, ... (emu_front.h) */
    EmuUi           ui;          /* the description, the settings' values (D-135) */
    double          seconds;     /* headless: how long the machine runs */
    const char     *rom_dir;     /* --rom-dir: Atari's firmware; NULL: config/ride-atari/roms */
    const char     *file;        /* a program, a disk or a tape; NULL: none */
    long            entry;       /* debugging: where the program starts (-1: none) */
} Options;

/* The controllers (Options ▸ Input..., config/ride-atari/input.json), each enabled while its
 * port has it. Joystick 1 the keypad's 8, 2, 4, 6 and 0 and the first gamepad (its D-pad and
 * left stick, A fire), joystick 2 the second gamepad; Up, Down, Left, Right, Fire in
 * ATARI_STICK_*'s order. Paddles 1-4 (ports 1 and 2's pairs) gamepads 1-4: the left stick's
 * left and right as an axis (emu_input_axis: where the knob is turned), A its button. */
enum {
    ATARI_JOYSTICK_1, ATARI_JOYSTICK_2, ATARI_PADDLE_1, ATARI_PADDLE_2, ATARI_PADDLE_3,
    ATARI_PADDLE_4, ATARI_CONTROLLER_COUNT
};
extern const EmuController ATARI_CONTROLLERS[ATARI_CONTROLLER_COUNT];

/* What a host key holds (front_key): a key of POKEY's (0-63), then the rest. */
enum {
    ATARI_HOLD_SHIFT = 64, ATARI_HOLD_CONTROL, ATARI_HOLD_BREAK, ATARI_HOLD_START,
    ATARI_HOLD_SELECT, ATARI_HOLD_OPTION, ATARI_HOLD_RESET, ATARI_HOLDS
};

/* The running emulator. */
typedef struct Front {
    const Options *o;
    AtariMachine  *m;
    EmuAudio      *audio;        /* NULL: headless or muted */
    bool           pal;          /* the video standard chosen */
    bool           basic;        /* BASIC on when the machine starts (Option not held) */
    bool           fast_load;    /* atari_machine_set_fast_load, kept for another model */
    bool           boot_option;  /* Option held until the OS boots (BASIC off) */
    bool           paddles[ATARI_PORTS];     /* each port's: paddles, or a joystick */
    bool           boot_tape;    /* Start and Space held until the recorder's motor starts */
    uint32_t       boot_commands;            /* the bus's commands when switched on */
    char           name[80];     /* the file opened's name, or "" */
    EmuTapeFile    disk_files[ATARI_DRIVES];  /* each drive's file, where what is written goes */
    EmuTapeFile    tape_file;    /* the tape's */
    uint32_t       palette[ATARI_COLORS];   /* its colors */
    uint64_t       pictures;     /* ANTIC's pictures when last drawn */
    uint8_t        held[ATARI_HOLDS];        /* host keys holding each (ATARI_HOLD_*) */
    EmuInput      *controllers;  /* the joysticks (D-112) */
    RdpServer     *server;       /* NULL unless debugging */
    AtariDebug    *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);
/* The command line's value of setting `which` (ATARI_SET_*), as a choice's id. */
const char *front_setting_id(const Options *o, int which);

/* A front end of options `o`; no machine yet. */
void front_init(Front *front, const Options *o);

/* Makes the machine of `model` and video standard `pal`, switched on: its firmware Atari's
 * from the ROMs' folder (--rom-dir or config/ride-atari/roms, any name: app_rom_find), else
 * Altirra's shipped in data/atari. False with why (Altirra's missing: the machine kept). */
bool front_make_machine(Front *front, const AtariModel *model, bool pal, CoreError *error);

/* Opens a program (.xex, .com, .obx), a disk (.atr), a tape (.cas) or a cartridge (.car, a
 * raw .rom), or a ZIP archive of one (its file `entry`; NULL: the first), the machine switched
 * on (without BASIC but for a cartridge): the program loaded as the OS boots
 * (atari_machine_load_xex), the disk in D1 booted, the tape booted (PLAY down, Start held as
 * the machine starts and Space for the OS's beep, until the recorder's motor starts), the
 * cartridge started. False with why in `error`. */
bool front_open(Front *front, const char *path, const char *entry, CoreError *error);
/* Whether ride-atari opens a file of this name (EmuOpenableFn, for the ZIP archives'). */
bool front_openable(CoreStr name);

/* Drive `drive`'s disk (Disk's menu): an .atr put in (or a ZIP archive's); a new blank one
 * (single density) at `path`; saved as an ATR at `path` (its file from then on); taken out.
 * What is written goes back to its file (not an archive's) when it is taken out, another is
 * put in, or ride-atari ends (front_flush_media). False with why in `error`. */
bool front_insert_disk(Front *front, unsigned drive, const char *path, const char *entry,
                       CoreError *error);
bool front_new_disk(Front *front, unsigned drive, const char *path, CoreError *error);
bool front_save_disk(Front *front, unsigned drive, const char *path, CoreError *error);
bool front_eject_disk(Front *front, unsigned drive, CoreError *error);

/* The tape (Tape's menu): a .cas put in (or a ZIP archive's), PLAY up; a new blank one at
 * `path`; saved as a CAS at `path` (its file from then on); taken out. What is recorded goes
 * back to its file as the disks' do. False with why in `error`. */
bool front_insert_tape(Front *front, const char *path, const char *entry, CoreError *error);
bool front_new_tape(Front *front, const char *path, CoreError *error);
bool front_save_tape(Front *front, const char *path, CoreError *error);
bool front_eject_tape(Front *front, CoreError *error);

/* The cartridge (Cartridge's menu): a .car or a raw .rom put in (or a ZIP archive's), the
 * machine switched on again; saved as a CAR file at `path`; taken out, the machine switched on
 * again. False with why in `error`. */
bool front_insert_cart(Front *front, const char *path, const char *entry, CoreError *error);
bool front_save_cart(Front *front, const char *path, CoreError *error);
void front_eject_cart(Front *front);

/* What the disks and the tape had written on them, back to their files. */
bool front_flush_media(Front *front, CoreError *error);

/* Fast load on or off; BASIC on or off (the machine switched on again). */
void front_set_fast_load(Front *front, bool on);
void front_set_basic(Front *front, bool on);
/* What port `port` has: paddles, or else a joystick (their controllers enabled, the machine
 * told). */
void front_set_paddles(Front *front, unsigned port, bool paddles);

/* The machine run to `until` (Option let go once the OS boots; Start and Space once the
 * recorder's motor starts). */
void front_run(Front *front, EmuTime until);

/* The front end's memory freed. */
void front_fini(Front *front);

/* What the title says: the file opened, the model and its video standard. */
void front_describe(const Front *front, CoreStrBuf *out);

/* Headless: runs --seconds (or to --screenshot-at), prints the text screen, saves the
 * screenshot; the exit status. */
int run_headless(Front *front);

/* A host key by position (plat's scancode), to the keyboard, the console or the joysticks. */
void front_key(Front *front, unsigned scancode, bool down);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The last complete picture (ATARI_GTIA_W x ATARI_GTIA_H): 0x00RRGGBB, `stride` pixels a row;
 * its shape on a television, as aspect_w:aspect_h. */
void front_render(const Front *front, uint32_t *pixels, int stride);
void front_aspect(const Front *front, int *aspect_w, int *aspect_h);
bool front_save_picture(const Front *front, const char *path, CoreError *error);

/* The machine served to the debugger (emu_debug_start: --entry, reached once the program is
 * loaded and run), the program's file name its module; false (why on stderr) if it cannot. */
bool debug_start(Front *front);
void debug_end(Front *front);

/* Serves the debugger with the picture in the IDE's screen (--screen); false (why on stderr)
 * if the screen cannot be opened. */
bool run_integrated(Front *front);

/* The IDE's keys (rdp_server_set_input), as front_key. */
void front_input(void *user, const RdpInput *input);

/* ---- window.cpp ------------------------------------------------------------- */

/* Runs the emulator in its window; the exit status. */
int window_run(Front *front);
/* Whether its window starts (headless): its description and its code agree (D-135). */
bool window_check(Front *front);

CORE_EXTERN_C_END

#endif /* APPS_RIDE_ATARI_APP_RIDE_ATARI_H */
