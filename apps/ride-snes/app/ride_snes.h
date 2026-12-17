/*
 * apps/ride-snes/app/ride_snes.h - The SNES emulator's front end, a library
 * (snesapp) that its program (apps/ride-snes/main.c: the options) links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing and
 * pictures of emu/front) and, unless it runs headless, an EmuWindow
 * (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_SNES_APP_RIDE_SNES_H
#define APPS_RIDE_SNES_APP_RIDE_SNES_H

#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/snes/snes_debug.h"
#include "emu/snes/snes_machine.h"

CORE_EXTERN_C_BEGIN

/* The settings (D-135; data/emulators/ride-snes.json describes them): the model (--machine).
 * SNES_SETTING_IDS names them. */
enum { SNES_SET_MACHINE, SNES_SETTING_COUNT };
extern const char *const SNES_SETTING_IDS[SNES_SETTING_COUNT];

typedef struct Options {
    EmuOptions      common;      /* --headless, --screenshot, ... (emu_front.h) */
    EmuUi           ui;          /* the description, the settings' values (D-135) */
    double          seconds;     /* headless: how long the machine runs */
    long            entry;       /* debugging: where the program starts (-1: none) */
    const char     *rom_dir;     /* --rom-dir: the APU's IPL ROM; NULL: config/ride-snes/roms */
    const char     *file;        /* a cartridge; NULL: none */
} Options;

/* The pads (Options ▸ Input..., config/ride-snes/input.json): pads 1 and 2, each B, Y,
 * Select, Start, Up, Down, Left, Right, A, X, L, R (SNES_PAD_*'s order). By default pad 1
 * Snes9x's keys (the arrows, C B, X Y, Space Select, Enter Start, V A, D X, A L, S R) and the
 * first gamepad (its D-pad and left stick, its buttons where the SNES pad's are: A B, B A,
 * X Y, Y X, LB L, RB R, Back Select, Start), pad 2 the keypad's 8, 2, 4, 6, its 0 B, 1 Y,
 * + Select, Enter Start, . A, 5 X, 7 L, 9 R and the second gamepad. */
enum { SNES_PAD_1, SNES_PAD_2, SNES_CONTROLLER_COUNT };
extern const EmuController SNES_CONTROLLERS[SNES_CONTROLLER_COUNT];

/* The running emulator. */
typedef struct Front {
    const Options *o;
    SnesMachine   *m;
    EmuAudio      *audio;        /* NULL headless, muted, or without a device */
    char           name[80];     /* the cartridge's file name, or "" */
    char          *save_path;    /* where its battery's SRAM is kept, or NULL (none) */
    char          *clock_path;   /* where its clock is kept, or NULL (none) */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    uint8_t        ipl[SNES_APU_IPL_SIZE];
    bool           has_ipl;      /* front_load_ipl found Nintendo's */
    RdpServer     *server;       /* NULL unless debugging */
    SnesDebug     *debug;
    EmuInput      *controllers;  /* the pads (D-112) */
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);
/* The command line's value of setting `which` (SNES_SET_*), as a choice's id. */
const char *front_setting_id(const Options *o, int which);

/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* Nintendo's IPL ROM for the APU (the user's, 20 §7), if it is in --rom-dir or
 * config/ride-snes/roms (by its SHA-1); else the machine has RIDE51's own (D-145). */
void front_load_ipl(Front *front);

/* Makes the machine of `model`, switched on (with the IPL ROM loaded), with the cartridge of
 * the one there was. */
void front_make_machine(Front *front, const SnesModel *model);

/* Opens a cartridge (.sfc, .smc) or a ZIP archive of one (its file `entry`; NULL: the
 * first) and switches the machine on again, its battery's SRAM read from its save (the one
 * there before kept first). False with why in `error` (not a SNES ROM, a coprocessor's, a
 * save not of the SRAM's size). */
bool front_open(Front *front, const char *path, const char *entry, CoreError *error);

/* The cartridge taken out (its SRAM kept first), the machine switched on again. False (the
 * cartridge still in) if the SRAM cannot be kept. */
bool front_eject(Front *front, CoreError *error);

/* The battery's SRAM written to config/ride-snes/saves/NAME.srm (NAME the ROM's file name
 * without its extension), from where it is read when the cartridge is opened. False with
 * why in `error`. */
bool front_flush_save(Front *front, CoreError *error);

/* The front end's memory freed (after front_flush_save). */
void front_fini(Front *front);

/* Whether ride-snes opens a file of this name (EmuOpenableFn, for the ZIP archives' files). */
bool front_openable(CoreStr name);

/* What the title says: the cartridge ("name (LoROM)", its region if it is not the model's),
 * or the model. */
void front_describe(const Front *front, CoreStrBuf *out);

/* A host key by position (plat's scancode), to the pads (SNES_CONTROLLERS). */
void front_key(Front *front, unsigned scancode, bool down);

/* Headless: runs --seconds (or to --screenshot-at), prints what is in, saves the screenshot;
 * the exit status. */
int run_headless(Front *front);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The last complete picture: SNES_PICTURE_WIDTH x front_picture_height, 0x00RRGGBB,
 * `stride` pixels a row. */
int  front_picture_height(const Front *front);
void front_render(const Front *front, uint32_t *pixels, int stride);
bool front_save_picture(const Front *front, const char *path, CoreError *error);

/* ---- Debugging (D-050) -------------------------------------------------------- */

/* The machine served to the debugger (emu_debug_start: --entry), the cartridge's file name
 * the module; false (why on stderr) if it cannot. */
bool debug_start(Front *front);
void debug_end(Front *front);

/* Serves the debugger with the picture in the IDE's screen (--screen); false (why on stderr)
 * if the screen cannot be opened. */
bool run_integrated(Front *front);

/* The IDE's keys (rdp_server_set_input), as front_key. */
void front_input(void *user, const RdpInput *in);

/* ---- window.cpp ------------------------------------------------------------- */

/* Runs the emulator in its window; the exit status. */
int window_run(Front *front);
/* Whether its window starts (headless): its description and its code agree (D-135). */
bool window_check(Front *front);

CORE_EXTERN_C_END

#endif /* APPS_RIDE_SNES_APP_RIDE_SNES_H */
