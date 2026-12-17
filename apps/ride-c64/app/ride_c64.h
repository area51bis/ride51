/*
 * apps/ride-c64/app/ride_c64.h - The C64 emulator's front end, a library
 * (c64app) that its program (apps/ride-c64/main.c: the options) links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing and
 * pictures of emu/front) and, unless it runs headless, an EmuWindow
 * (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_C64_APP_RIDE_C64_H
#define APPS_RIDE_C64_APP_RIDE_C64_H

#include "emu/c64/c64_debug.h"
#include "emu/c64/c64_machine.h"
#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"

CORE_EXTERN_C_BEGIN

/* The settings (D-135; data/emulators/ride-c64.json describes them): the model (--machine),
 * the disk drive (--drive: 1541, 1541-ii, none), fast load (--fast-load). C64_SETTING_IDS
 * names them. */
enum { C64_SET_MACHINE, C64_SET_DRIVE, C64_SET_FAST_LOAD, C64_SETTING_COUNT };
extern const char *const C64_SETTING_IDS[C64_SETTING_COUNT];

typedef struct Options {
    EmuOptions      common;      /* --headless, --screenshot, ... (emu_front.h) */
    EmuUi           ui;          /* the description, the settings' values (D-135) */
    double          seconds;     /* headless: how long the machine runs */
    const char     *rom_dir;     /* --rom-dir: the firmware; NULL: config/ride-c64/roms */
    const char     *file;        /* a program or a tape; NULL: none */
    long            entry;       /* debugging: where the program starts (-1: none) */
} Options;

/* The joysticks (Options ▸ Input..., config/ride-c64/input.json): joystick 2 (the port most
 * games read) the keypad's 8, 2, 4, 6 and 0 and the first gamepad (its D-pad and left stick,
 * A fire), joystick 1 the second gamepad. Up, Down, Left, Right, Fire in C64_JOY_*'s order. */
enum { C64_JOYSTICK_2, C64_JOYSTICK_1, C64_CONTROLLER_COUNT };
extern const EmuController C64_CONTROLLERS[C64_CONTROLLER_COUNT];

/* The running emulator. */
typedef struct Front {
    const Options *o;
    C64Machine    *m;
    EmuAudio      *audio;        /* NULL: headless or muted */
    C64Roms        roms;         /* the firmware found */
    char           name[80];     /* the program's file name, or "" */
    uint8_t       *program;      /* a PRG file waiting for the KERNAL (its bytes), or NULL */
    size_t         program_size;
    bool           tape_run;     /* a tape's first program loaded and run when BASIC waits */
    const char    *typing;       /* typed when BASIC waits (a disk's LOAD and RUN), or NULL */
    EmuTapeFile    tape_file;    /* the tape's name, and where what is saved goes back */
    const C64DriveModel *drive;  /* the drive chosen, NULL: none (no DOS: none either) */
    EmuTapeFile    disk_file;    /* the disk's file, where what is written goes back */
    EmuTapeFile    cart_file;    /* the cartridge's file, where its flash goes back */
    bool           fast_load;    /* c64_machine_set_fast_load, kept for another model */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    uint8_t        held[C64_KEYS];   /* host keys holding each key */
    EmuInput      *controllers;  /* the joysticks (D-112) */
    RdpServer     *server;       /* NULL unless debugging */
    C64Debug      *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);
/* The command line's value of setting `which` (C64_SET_*), as a choice's id. */
const char *front_setting_id(const Options *o, int which);

/* A front end of options `o`, its firmware found in the ROMs' folder (--rom-dir or
 * config/ride-c64/roms, app_rom_find; the drive's DOS if there, else no drive); no machine
 * yet. False with why (a ROM missing). */
bool front_init(Front *front, const Options *o, CoreError *error);

/* Makes the machine of `model`, switched on (the tape kept in its datasette, the disk in its
 * drive). */
void front_make_machine(Front *front, const C64Model *model);

/* Opens a program (.prg), a tape archive (.t64: its first file), a tape (.tap), a disk (.d64)
 * or a cartridge (.crt), or a ZIP archive of one (its file `entry`; NULL: the first), the
 * machine switched on: a program put in memory once the KERNAL waits for a key, RUN typed if
 * it is BASIC's (loaded at 0801h); a tape in the datasette, PLAY down, Shift+RUN/STOP typed
 * (LOAD and RUN: its first program); a disk in the 1541, LOAD"*",8,1 and RUN typed; a
 * cartridge in the expansion port. False with why in `error`. */
bool front_open(Front *front, const char *path, const char *entry, CoreError *error);

/* The datasette's tape (Tape's menu): a .tap put in (or a ZIP archive's), PLAY up; a new
 * blank one at `path`; the tape saved at `path` (its file from then on); taken out. What is
 * written on a tape goes back to its file (not an archive's) when it is taken out, another
 * is put in, or ride-c64 ends (front_flush_tape). False with why in `error`. */
bool front_insert_tape(Front *front, const char *path, const char *entry, CoreError *error);
bool front_new_tape(Front *front, const char *path, CoreError *error);
bool front_save_tape(Front *front, const char *path, CoreError *error);
bool front_eject_tape(Front *front, CoreError *error);
bool front_flush_tape(Front *front, CoreError *error);

/* The 1541's disk (Disk's menu), as the tape's: a .d64 put in (or a ZIP archive's); a new
 * blank one (never formatted: the DOS's N: formats it) at `path`; the disk saved as a D64 at
 * `path` (its file from then on); taken out. What is written on it goes back to its file
 * (not an archive's) when it is taken out, another is put in, or ride-c64 ends
 * (front_flush_disk). False with why in `error` (no drive: none chosen, or its DOS
 * missing). */
bool front_insert_disk(Front *front, const char *path, const char *entry, CoreError *error);
bool front_new_disk(Front *front, const char *path, CoreError *error);
bool front_save_disk(Front *front, const char *path, CoreError *error);
bool front_eject_disk(Front *front, CoreError *error);
bool front_flush_disk(Front *front, CoreError *error);

/* The expansion port's cartridge (Cartridge's menu): a .crt put in (or a ZIP archive's), the
 * machine reset; saved as a CRT at `path` (its file from then on); taken out (reset). What is
 * written on its flash (EasyFlash) goes back to its file as a disk's does (front_flush_cart).
 * False with why in `error`. */
bool front_insert_cart(Front *front, const char *path, const char *entry, CoreError *error);
bool front_save_cart(Front *front, const char *path, CoreError *error);
bool front_eject_cart(Front *front, CoreError *error);
bool front_flush_cart(Front *front, CoreError *error);

/* The disk drive chosen (NULL: none), the machine made again with it; the disk taken out
 * first if it has nowhere to go (false if it cannot be written back: the drive kept). False
 * with why too when the drive's DOS is missing (no drive then). */
bool front_set_drive(Front *front, const C64DriveModel *drive, CoreError *error);

/* The chosen drive's setting id (c64_drive_model_find's, or "none"). */
const char *front_drive_id(const Front *front);

/* Fast load on or off (c64_machine_set_fast_load). */
void front_set_fast_load(Front *front, bool on);

/* With fast load, the tape or the 1541 busy (c64_machine_tape_busy, c64_machine_drive_busy):
 * the window runs at full speed. */
bool front_loading(const Front *front);

/* The machine run to `until`, the SID's sound off while fast load runs at full speed (heard
 * at real speed only; its registers keep their time). */
void front_run(Front *front, EmuTime until);

/* The front end's memory freed. */
void front_fini(Front *front);

/* Whether ride-c64 opens a file of this name (EmuOpenableFn, for the ZIP archives' files). */
bool front_openable(CoreStr name);

/* What the title says: the program and the model, or the model. */
void front_describe(const Front *front, CoreStrBuf *out);

/* Headless: runs --seconds (or to --screenshot-at), prints the text screen, saves the
 * screenshot; the exit status. */
int run_headless(Front *front);

/* A host key by position (plat's scancode), to the keyboard's matrix or the joysticks. */
void front_key(Front *front, unsigned scancode, bool down);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The picture's size, and the last complete one: 0x00RRGGBB, `stride` pixels a row. */
int  front_picture_width(const Front *front);
int  front_picture_height(const Front *front);
void front_render(const Front *front, uint32_t *pixels, int stride);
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

#endif /* APPS_RIDE_C64_APP_RIDE_C64_H */
