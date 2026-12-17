/*
 * apps/ride-gb/app/ride_gb.h - The Game Boy emulator's front end, a library
 * (gbapp) that its program (apps/ride-gb/main.c: the options) links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing and
 * pictures of emu/front) and, unless it runs headless, an EmuWindow
 * (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_GB_APP_RIDE_GB_H
#define APPS_RIDE_GB_APP_RIDE_GB_H

#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/gb/gb_debug.h"
#include "emu/gb/gb_machine.h"

CORE_EXTERN_C_BEGIN

/* The settings (D-135; data/emulators/ride-gb.json describes them): the model (--machine).
 * GB_SETTING_IDS names them. */
enum { GB_SET_MACHINE, GB_SETTING_COUNT };
extern const char *const GB_SETTING_IDS[GB_SETTING_COUNT];

typedef struct Options {
    EmuOptions  common;      /* --headless, --screenshot, ... (emu_front.h) */
    EmuUi       ui;          /* the description, the settings' values (D-135) */
    double      seconds;     /* headless: how long the machine runs */
    const char *file;        /* a cartridge; NULL: none */
    const char *rom_dir;     /* --rom-dir: the boot ROMs; NULL: config/ride-gb/roms */
    long        entry;       /* debugging: where the program starts (-1: none) */
} Options;

/* The running emulator. */
typedef struct Front {
    const Options *o;
    GbMachine     *m;
    EmuAudio      *audio;        /* NULL headless, muted, or without a device */
    char           name[80];     /* the cartridge's file name, or "" */
    char          *save_path;    /* where its battery RAM (and clock) is kept, or NULL */
    EmuInput      *controllers;  /* the pad (D-112) */
    uint8_t        pad;          /* what it holds (GB_PAD_*) */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    RdpServer     *server;       /* NULL unless debugging */
    GbDebug       *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);
/* The command line's value of setting `which` (GB_SET_*), as a choice's id. */
const char *front_setting_id(const Options *o, int which);

/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* Makes the machine of `model`, switched on, with the cartridge of the one there was; its
 * boot ROM run first when the ROMs' folder has it (the user's dump, found by its SHA-1). */
void front_make_machine(Front *front, const GbModel *model);

/* Opens a cartridge (.gb, .gbc) or a ZIP archive of one (its file `entry`; NULL: the first) and
 * switches the machine on again, its battery RAM (and clock) read from its save (the one
 * there before kept first). False with why in `error`. */
bool front_open(Front *front, const char *path, const char *entry, CoreError *error);

/* The cartridge taken out (its battery RAM kept first), the machine switched on again.
 * False (the cartridge still in) if the RAM cannot be kept. */
bool front_eject(Front *front, CoreError *error);

/* The battery's RAM (and the MBC3's clock, gb_cart_kept) written to
 * config/ride-gb/saves/NAME.sav (NAME the ROM's file name without its extension), from
 * where it is read when the cartridge is opened. */
bool front_flush_save(Front *front, CoreError *error);

/* The front end's memory freed (after front_flush_save). */
void front_fini(Front *front);

/* The pad (Options ▸ Input..., config/ride-gb/input.json): the directions, A, B, Select,
 * Start. By default mGBA's keys (the arrows, X A, Z B, Backspace Select, Return Start) and
 * the first gamepad (its D-pad and left stick, A A, X B, Back Select, Start). */
extern const EmuController GB_CONTROLLERS[1];

/* A host key by position (plat's scancode) to the pad. */
void front_key(Front *front, unsigned scancode, bool down);

/* Whether ride-gb opens a file of this name (EmuOpenableFn, for the ZIP archives' files). */
bool front_openable(CoreStr name);

/* What the title says: the cartridge ("name (TITLE, MBC)"), or the model. */
void front_describe(const Front *front, CoreStrBuf *out);

/* Headless: runs --seconds (or to --screenshot-at), prints what is in, saves the screenshot;
 * the exit status. */
int run_headless(Front *front);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The last complete picture, GB_SCREEN_W x GB_SCREEN_H, 0x00RRGGBB, `stride` pixels a row. */
void front_render(const Front *front, uint32_t *pixels, int stride);
bool front_save_picture(const Front *front, const char *path, CoreError *error);

/* The machine served to the debugger (emu_debug_start: --entry, reached once the boot ROM is
 * gone), the cartridge's file name its module; false (why on stderr) if it cannot. */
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

#endif /* APPS_RIDE_GB_APP_RIDE_GB_H */
