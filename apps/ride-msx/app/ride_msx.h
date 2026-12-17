/*
 * apps/ride-msx/app/ride_msx.h - The MSX emulator's front end, a library
 * (msxapp) that its program (apps/ride-msx/main.c: the options) links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing,
 * audio and pictures of emu/front) and, unless it runs headless, an
 * EmuWindow (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_MSX_APP_RIDE_MSX_H
#define APPS_RIDE_MSX_APP_RIDE_MSX_H

#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/disk/disk_image.h"
#include "emu/msx/msx_debug.h"
#include "emu/msx/msx_machine.h"

CORE_EXTERN_C_BEGIN

#define MSX_MUSIC_SLOT 1u        /* cartridge slot 2 */

/* The settings (D-135; data/emulators/ride-msx.json describes them): the model (--machine), the
 * joystick (--joystick), slot 1's mapper (--mapper), MSX-MUSIC in slot 2 (--msx-music), fast
 * load (--fast-load), the drive Disk's commands act on (the menus'). */
enum { MSX_SET_MACHINE, MSX_SET_JOYSTICK, MSX_SET_MAPPER, MSX_SET_MSX_MUSIC, MSX_SET_FAST_LOAD,
       MSX_SET_DRIVE, MSX_SETTING_COUNT };
extern const char *const MSX_SETTING_IDS[MSX_SETTING_COUNT];

typedef struct Options {
    EmuOptions      common;      /* --headless, --screenshot, ... (emu_front.h) */
    EmuUi           ui;          /* the description, the settings' values (D-135) */
    const char     *rom_dir;     /* NULL: data/msx (C-BIOS), config/ride-msx/roms (the user's) */
    bool            auto_load;   /* a tape: its first program run once the BIOS has started */
    double          seconds;     /* headless: how long the machine runs */
    long            entry;       /* debugging: where the program starts (-1: none) */
    const char     *file;        /* a cartridge or a tape; NULL: none */
} Options;

/* The joysticks (Options ▸ Input..., config/ride-msx/input.json): joysticks 1 and 2, each up,
 * down, left, right, button A and button B. By default the arrows, Left Alt and Right Alt
 * joystick 1's (with the Joystick option: front_set_joystick), the first gamepad joystick 1
 * (its D-pad and left stick, A and B), the second joystick 2. */
enum { MSX_JOYSTICK_1, MSX_JOYSTICK_2, MSX_CONTROLLER_COUNT };
extern const EmuController MSX_CONTROLLERS[MSX_CONTROLLER_COUNT];

/* The running emulator. */
typedef struct Front {
    const Options *o;
    MsxMachine    *m;
    EmuAudio      *audio;        /* NULL headless, muted, or without a device */
    char          *input;        /* --input, "\n" as '\r' */
    char           name[80];     /* the first cartridge's file name, or "" */
    EmuTapeFile    tape_file;    /* the tape's name, and where what is saved goes back */
    char           disk_name[80];   /* drive A's disk's file name, or "" */
    EmuDiskFiles   disks;        /* where each drive's disk is written back */
    bool           tape_traps;   /* fast load, as the window's menu has it */
    bool           auto_load;    /* the tape's first program to run once the BIOS has started */
    const char    *after_load;   /* typed once the tape stops (RUN after CLOAD), or NULL */
    bool           loaded;       /* the tape has turned since after_load was set */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    EmuTime        ready;        /* when the BIOS has started after power on */
    uint8_t        held[MSX_KEY_COUNT];   /* host keys holding each MSX key */
    bool           joystick;     /* joystick 1's keys are its (the arrows and the Alt keys) */
    EmuInput      *controllers;  /* the joysticks (D-112) */
    RdpServer     *server;      /* NULL unless debugging */
    MsxDebug      *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);
/* The command line's value of setting `which` (MSX_SET_*): a toggle's 0 or 1, a choice's
 * id. */
int         front_setting(const Options *o, int which);
const char *front_setting_id(const Options *o, int which);
/* The mapper setting's value ("auto", "konami") as a mapper (MSX_MAPPER_GUESS: guessed), and
 * back. */
MsxMapper   front_mapper_of(const char *value);
const char *front_mapper_id(MsxMapper mapper);

/* The front end's end: the machine, the joysticks, the tape's path, --input. */
void front_fini(Front *front);

/* Makes the machine of `model` (powered on, its ROMs from --rom-dir,
 * data/msx or config/ride-msx/roms), the cartridges, the tape and the disk
 * interface with its disks of the one there was moved into it (a model
 * without MSX-BASIC takes no disk interface: its disks are written back
 * and left out). False with why in `error` (a ROM missing: the old
 * machine stays). */
bool front_make_machine(Front *front, const MsxModel *model, CoreError *error);

/* Types `text` once the BIOS has started after power on (at once if it has). */
void front_type_at_boot(Front *front, const char *text);

/* Opens a cartridge's ROM (.rom, .mx1, .mx2) or a ZIP archive of one (its
 * file `entry`; NULL: the first) into cartridge slot `slot` (0, 1), with
 * `mapper` (MSX_MAPPER_GUESS: guessed, msx_cart_guess), and switches the
 * machine on again, as one must. False with why in `error`. */
bool front_open_cartridge(Front *front, unsigned slot, const char *path, const char *entry,
                          MsxMapper mapper, CoreError *error);

/* Puts a tape (.cas, .tsx, .tzx, or a ZIP archive of one) in the deck, PLAY down. With
 * `auto_load`, its first program runs once the BIOS has started: a binary file started now,
 * the machine run to that moment (msx_machine_start_tape_program: a debugger's --entry is
 * reached), else what loads it typed by front_poll (CLOAD and RUN, RUN"CAS:"), which needs
 * MSX-BASIC: refused on C-BIOS. */
bool front_open_tape(Front *front, const char *path, const char *entry, bool auto_load,
                     CoreError *error);

/* The disk interface plugged in (its ROM, nms1200_6.rom, from --rom-dir or config/ride-msx/roms,
 * checked: msx_disk_rom) or out (its disks written back first), the machine switched on
 * again. It needs MSX-BASIC: refused on C-BIOS; a model with its own drive has it always
 * (out: refused). False with why in `error`. */
bool front_plug_disk(Front *front, bool plugged, CoreError *error);

/* A disk image (.dsk, raw 320 to 720 KB or a CPC DSK; or a ZIP archive of one) into drive
 * `drive` (0: A, 1: B; one the machine has), the disk interface plugged in first if it is not
 * (front_plug_disk);
 * the drive's disk before written back. Its changes are written back to its file when it is
 * ejected, the interface is unplugged, or ride-msx ends (front_flush_disks); a disk from an
 * archive keeps them only by Save as (front_save_disk). */
bool front_insert_disk(Front *front, unsigned drive, const char *path, const char *entry,
                       CoreError *error);

/* Drive `drive`'s disk written back (if changed) and taken out; false (the disk still in)
 * if it cannot be written. */
bool front_eject_disk(Front *front, unsigned drive, CoreError *error);

/* Drive `drive`'s disk saved at `path` (.dsk, raw), written back there from then on. */
bool front_save_disk(Front *front, unsigned drive, const char *path, CoreError *error);

/* Every changed disk written back; false with the first failure in `error`. */
bool front_flush_disks(Front *front, CoreError *error);

/* The MSX2's clock's memory (what its battery keeps: the BIOS's settings) written to
 * config/ride-msx/<model>.cmos; nothing on a model without the clock. */
bool front_save_clock(Front *front, CoreError *error);

/* MSX-MUSIC (C-BIOS's music ROM and the YM2413, D-105) into cartridge slot 2, or taken
 * out: the machine switched on again. False with why if slot 2 holds the disk interface or
 * the ROM is not in data/msx. */
bool front_msx_music(Front *front, bool in, CoreError *error);

/* MSX-MUSIC is in cartridge slot 2. */
CORE_INLINE bool front_has_msx_music(const Front *front)
{
    const MsxCart *cart = msx_machine_cartridge(front->m, MSX_MUSIC_SLOT);
    return cart != NULL && cart->opll;
}

/* A cartridge into slot 1, a tape or a disk into drive A, by the file's name. */
bool front_open(Front *front, const char *path, const char *entry, MsxMapper mapper,
                bool auto_load, CoreError *error);

/* What has to happen as the machine runs: --auto-load's program once the BIOS has started,
 * RUN once CLOAD has loaded. Called after each run. */
void front_poll(Front *front);

/* With fast load, the tape turning: the window runs at full speed. */
CORE_INLINE bool front_loading(const Front *front)
{
    return front->tape_traps && msx_machine_loading(front->m);
}

/* What the MSX saved on the tape (a CAS file's, not in a ZIP archive) written back to its
 * file, if it saved anything since; false with why in `error`. */
bool front_flush_tape(Front *front, CoreError *error);

/* The tape saved at `path` (.cas: the tape's blocks and what was saved), written back there
 * from then on; only a tape that takes what is saved (msx_machine_tape_cas). */
bool front_save_tape(Front *front, const char *path, CoreError *error);

/* A blank tape (an empty file at `path`) in the deck, the tape there before written back. */
bool front_new_tape(Front *front, const char *path, CoreError *error);

/* The tape written back (front_flush_tape) and taken out; false (the tape still in) if it
 * cannot be written. */
bool front_eject_tape(Front *front, CoreError *error);

/* The cartridge in `slot` taken out, the machine switched on again. */
void front_eject(Front *front, unsigned slot);

/* The cartridge in `slot` with another mapper (reopened from its ROM),
 * the machine switched on again; false if it cannot have it. */
bool front_set_mapper(Front *front, unsigned slot, MsxMapper mapper, CoreError *error);

/* Whether ride-msx opens a file of this name (EmuOpenableFn, for the ZIP archives' files). */
bool front_openable(CoreStr name);

/* What the title says of the cartridges, the tape and drive A's disk: "name (ASCII8,
 * guessed)", the tape's, the disk's. */
void front_describe(const Front *front, CoreStrBuf *out);

/* Headless: runs --seconds (or to --screenshot-at), prints the screen's
 * text, saves the screenshot; the exit status. */
int run_headless(Front *front);

/* Joystick 1's keys (by default the arrows and the Alt keys) as its (on) or as the
 * keyboard's (off); its gamepads are its either way. */
void front_set_joystick(Front *front, bool on);

/* A host key by position (plat's scancode), as the MSX's keyboard lies:
 * letters, digits and the keys around them, Return and the keypad's
 * Enter, Space, either Shift, Left Ctrl as CTRL, Left Alt as GRAPH, Right
 * Alt as CODE, Caps Lock, F1-F5, Esc, Tab, Backspace as BS, Delete as
 * DEL, Insert as INS, Home as HOME, End as SELECT, F6 and Pause as STOP,
 * the arrows, the keypad's keys as the MSX's. An MSX key is down while
 * any host key holds it. With the joystick (front_set_joystick) the arrows
 * move joystick 1, Left Alt is its button A, Right Alt its button B. */
void front_key(Front *front, unsigned scancode, bool down);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The last complete picture: tms_picture_width x the VDP's height, 0x00RRGGBB, `stride`
 * pixels a row. */
void front_render(const Front *front, uint32_t *pixels, int stride);

/* The last complete picture as a PNG (front_render's; the V9938's lines twice, for its half
 * pixels). */
bool front_save_picture(const Front *front, const char *path, CoreError *error);

/* ---- Debugging (D-050) -------------------------------------------------------- */

/* The machine served to the debugger (emu_debug_start: --entry); false (why
 * on stderr) if it cannot. */
bool debug_start(Front *front);
void debug_end(Front *front);

/* Serves the debugger with the picture in the IDE's screen (--screen);
 * false (why on stderr) if the screen cannot be opened. */
bool run_integrated(Front *front);

/* The IDE's keys (rdp_server_set_input), as front_key. */
void front_input(void *user, const RdpInput *in);

/* ---- window.cpp ------------------------------------------------------------- */

/* Runs the emulator in its window; the exit status. */
int window_run(Front *front);
/* Whether its window starts (headless): its description and its code agree (D-135). */
bool window_check(Front *front);

CORE_EXTERN_C_END

#endif /* APPS_RIDE_MSX_APP_RIDE_MSX_H */
