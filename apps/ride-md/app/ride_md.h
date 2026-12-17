/*
 * apps/ride-md/app/ride_md.h - The Mega Drive emulator's front end, a library
 * (mdapp) that its program (apps/ride-md/main.c: the options) links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing and
 * pictures of emu/front) and, unless it runs headless, an EmuWindow
 * (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_MD_APP_RIDE_MD_H
#define APPS_RIDE_MD_APP_RIDE_MD_H

#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/md/md_debug.h"
#include "emu/md/md_machine.h"

CORE_EXTERN_C_BEGIN

/* The settings (D-135; data/emulators/ride-md.json describes them): the model (--machine),
 * the TMSS (--tmss), what is in ports 1 and 2 (--pad1, --pad2: none, three or six,
 * MdPadType's order). MD_SETTING_IDS names them. */
enum { MD_SET_MACHINE, MD_SET_TMSS, MD_SET_PAD1, MD_SET_PAD2, MD_SETTING_COUNT };
extern const char *const MD_SETTING_IDS[MD_SETTING_COUNT];

typedef struct Options {
    EmuOptions  common;      /* --headless, --screenshot, ... (emu_front.h) */
    EmuUi       ui;          /* the description, the settings' values (D-135) */
    double      seconds;     /* headless: how long the machine runs */
    const char *file;        /* a cartridge; NULL: none */
    const char *rom_dir;     /* --rom-dir: the TMSS's ROM; NULL: config/ride-md/roms */
    long        entry;       /* debugging: where the program starts (-1: none) */
} Options;

/* The running emulator. */
typedef struct Front {
    const Options *o;
    MdMachine     *m;
    EmuAudio      *audio;        /* NULL headless, muted, or without a device */
    char           name[80];     /* the cartridge's file name, or "" */
    char          *save_path;    /* where its battery's SRAM is kept, or NULL (none) */
    EmuInput      *controllers;  /* the pads (D-112) */
    bool           tmss;         /* the console has the TMSS */
    MdPadType      pad_type[MD_PORT_PADS];
    uint16_t       pad[MD_PADS]; /* what each holds (MD_PAD_*; 3 and 4 the J-Cart's) */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    RdpServer     *server;       /* NULL unless debugging */
    MdDebug       *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);
/* The command line's value of setting `which` (MD_SET_*), as a choice's id. */
const char *front_setting_id(const Options *o, int which);

/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* Makes the machine of `model`, switched on, with the cartridge of the one there was; with the
 * TMSS if `tmss` says so, its ROM when the ROMs' folder has it. */
void front_make_machine(Front *front, const MdModel *model);

/* Opens a cartridge (.md, .bin, .gen, .smd) or a ZIP archive of one (its file `entry`;
 * NULL: the first) and switches the machine on again, its battery's SRAM read from its save
 * (the one there before kept first). False with why in `error`. */
bool front_open(Front *front, const char *path, const char *entry, CoreError *error);

/* The cartridge taken out (its SRAM kept first), the machine switched on again. False (the
 * cartridge still in) if the SRAM cannot be kept. */
bool front_eject(Front *front, CoreError *error);

/* The battery's SRAM written to config/ride-md/saves/NAME.srm (NAME the ROM's file name
 * without its extension), from where it is read when the cartridge is opened. */
bool front_flush_save(Front *front, CoreError *error);

/* The front end's memory freed (after front_flush_save). */
void front_fini(Front *front);

/* The controllers (Options ▸ Input..., config/ride-md/input.json): pads 1 and 2 (the
 * directions, A, B, C, Start, X, Y, Z, Mode). By default pad 1 on the arrows, A S D (A B C),
 * Q W E (X Y Z), Return (Start), F (Mode); each pad on its gamepad (A B, RB as C, X Y, LB
 * as Z, Start, Back as Mode). */
extern const EmuController MD_CONTROLLERS[];

/* A host key by position (plat's scancode) to the pads. */
void front_key(Front *front, unsigned scancode, bool down);

/* What is in port `port` (0, 1): a pad of three or six buttons, or nothing. */
void front_set_pad_type(Front *front, unsigned port, MdPadType type);

/* Whether ride-md opens a file of this name (EmuOpenableFn, for the ZIP archives' files). */
bool front_openable(CoreStr name);

/* What the title says: the cartridge ("name (title)", the regions it is for when the
 * model's is not one of them), or the model. */
void front_describe(const Front *front, CoreStrBuf *out);

/* Headless: runs --seconds (or to --screenshot-at), prints what is in, saves the screenshot;
 * the exit status. */
int run_headless(Front *front);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The last complete picture: front_picture_width x front_picture_height, 0x00RRGGBB,
 * `stride` pixels a row; H32's rows stretched to 320 when the picture has H40's. */
int  front_picture_width(const Front *front);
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

#endif /* APPS_RIDE_MD_APP_RIDE_MD_H */
