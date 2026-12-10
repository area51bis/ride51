/*
 * apps/nes51/app/nes51.h - The NES emulator's front end, a library
 * (nes51app) that its program (apps/nes51/main.c: the options) links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing,
 * audio and pictures of emu/front) and, unless it runs headless, an
 * EmuWindow (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_NES51_APP_NES51_H
#define APPS_NES51_APP_NES51_H

#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/nes/nes_debug.h"
#include "emu/nes/nes_machine.h"

CORE_EXTERN_C_BEGIN

typedef struct Options {
    EmuOptions      common;      /* --headless, --screenshot, ... (emu_front.h) */
    const NesModel *model;       /* --machine */
    double          seconds;     /* headless: how long the machine runs */
    long            entry;       /* debugging: where the program starts (-1: none) */
    const char     *rom_dir;     /* --rom-dir: the FDS's BIOS; NULL: config/nes51/roms */
    const char     *file;        /* a cartridge or a disk; NULL: none */
} Options;

/* The pads (Options ▸ Input..., config/nes51/input.json): pads 1 and 2, each A, B, Select,
 * Start, Up, Down, Left, Right (NES_PAD_*'s order), pad 2 also the Famicom's microphone. By
 * default pad 1 FCEUX's keys (the arrows, F A, D B, S Select, Enter Start) and the first
 * gamepad (its D-pad and left stick, A A, X B, Back Select, Start), pad 2 the keypad's 8, 2,
 * 4, 6, its . A, 0 B, + Select, Enter Start and the second gamepad, M the microphone. */
enum { NES_PAD_1, NES_PAD_2, NES_CONTROLLER_COUNT };
extern const EmuController NES_CONTROLLERS[NES_CONTROLLER_COUNT];

/* The running emulator. */
typedef struct Front {
    const Options *o;
    NesMachine    *m;
    EmuAudio      *audio;        /* NULL headless, muted, or without a device */
    char           name[80];     /* the cartridge's file name, or "" */
    char          *save_path;    /* where its battery RAM or disk is kept, or NULL (none) */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    EmuInput      *controllers;  /* the pads (D-112) */
    RdpServer     *server;       /* NULL unless debugging */
    NesDebug      *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* Makes the machine of `model`, switched on, with the cartridge of the one there was. */
void front_make_machine(Front *front, const NesModel *model);

/* Opens a cartridge (.nes), a disk (.fds: in the FDS's RAM adapter, with the BIOS found in
 * the ROMs' folder, app_rom_find) or a ZIP archive of one (its file `entry`; NULL: the first)
 * and switches the machine on again; its battery RAM read from its save, a disk's sides
 * taken from its (front_flush_save), the medium there before kept first. False with why in
 * `error` (not an NES file, an unknown mapper, no BIOS, a save not of the RAM's or the
 * disk's size). */
bool front_open(Front *front, const char *path, const char *entry, CoreError *error);

/* The cartridge taken out (its battery RAM kept first), the machine switched on again.
 * False (the cartridge still in) if the RAM cannot be kept. */
bool front_eject(Front *front, CoreError *error);

/* The cartridge's battery RAM (nes_cart_kept: the PRG RAM, a chip's own RAM after it) written
 * to config/nes51/saves/NAME.sav (NAME the ROM's file name without its extension), a disk
 * written to NAME.fds (its sides, no header), from where they are read when it is inserted
 * (18 §5). False with why in `error`. */
bool front_flush_save(Front *front, CoreError *error);

/* The front end's memory freed (after front_flush_save). */
void front_fini(Front *front);

/* Whether nes51 opens a file of this name (EmuOpenableFn, for the ZIP archives' files). */
bool front_openable(CoreStr name);

/* What the title says: the cartridge ("name (NROM)", its region if it is not the model's),
 * or the model. */
void front_describe(const Front *front, CoreStrBuf *out);

/* Headless: runs --seconds (or to --screenshot-at), prints what is in, saves the screenshot;
 * the exit status. */
int run_headless(Front *front);

/* A host key by position (plat's scancode), to the pads (NES_CONTROLLERS). */
void front_key(Front *front, unsigned scancode, bool down);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The last complete picture: NES_PICTURE_WIDTH x NES_PICTURE_HEIGHT, 0x00RRGGBB, `stride`
 * pixels a row. */
void front_render(const Front *front, uint32_t *pixels, int stride);

/* The last complete picture as a PNG (front_render's). */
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

CORE_EXTERN_C_END

#endif /* APPS_NES51_APP_NES51_H */
