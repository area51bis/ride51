/*
 * apps/sms51/app/sms51.h - The Master System emulator's front end, a
 * library (sms51app) that its program (apps/sms51/main.c: the options)
 * links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing,
 * audio and pictures of emu/front) and, unless it runs headless, an
 * EmuWindow (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_SMS51_APP_SMS51_H
#define APPS_SMS51_APP_SMS51_H

#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/sms/sms_debug.h"
#include "emu/sms/sms_machine.h"

CORE_EXTERN_C_BEGIN

typedef struct Options {
    EmuOptions      common;      /* --headless, --screenshot, ... (emu_front.h) */
    const SmsModel *model;       /* --machine */
    SmsMapper       mapper;      /* --mapper (SMS_MAPPER_GUESS: guessed) */
    double          seconds;     /* headless: how long the machine runs */
    bool            card;        /* --card: the file is a card */
    bool            bios;        /* --bios: the machine boots through its BIOS */
    const char     *rom_dir;     /* --rom-dir; NULL: config/sms51/roms */
    int             phaser;      /* --phaser: the Light Phaser's port (0, 1), or -1 */
    long            entry;       /* debugging: where the program starts (-1: none) */
    const char     *file;        /* a cartridge (or a card); NULL: none */
} Options;

/* The running emulator. */
typedef struct Front {
    const Options *o;
    SmsMachine    *m;
    EmuAudio      *audio;        /* NULL headless, muted, or without a device */
    char           name[SMS_MEDIA][80];   /* each medium's file name, or "" */
    char          *save_path;    /* where the cartridge's RAM is kept, or NULL (none) */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    uint8_t        pad[SMS_PADS];   /* each pad's SMS_PAD_* held */
    bool           pause_held;      /* the Pause button down (it pauses as it goes down) */
    EmuInput      *controllers;  /* the pads and the Pause button (D-112) */
    int            phaser;       /* the Light Phaser's port (0, 1), or -1 */
    bool           bios;         /* the machine boots through its BIOS (front_make_machine) */
    RdpServer     *server;       /* NULL unless debugging */
    SmsDebug      *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* Makes the machine of `model`, switched on, with the media of the one there was (a card
 * left out on a model without the slot) and, with front->bios, the model's BIOS: the first
 * file by name in --rom-dir or config/sms51/roms that is one of its dumps (by SHA-1). False
 * with why in `error` (no such BIOS: the old machine stays). */
bool front_make_machine(Front *front, const SmsModel *model, CoreError *error);

/* Opens a ROM (.sms; .bin with a Master System's header) or a ZIP archive of one (its file
 * `entry`; NULL: the first) as `medium`,
 * a cartridge with `mapper` (SMS_MAPPER_GUESS: guessed, sms_cart_guess) or a card (no
 * mapper), and switches the machine on again, as one must; a cartridge's RAM read from its
 * save (front_flush_save), the cartridge there before kept first. False with why in `error`
 * (a card on a model without the slot, a save not of the mapper's size). */
bool front_open(Front *front, SmsMedium medium, const char *path, const char *entry,
                SmsMapper mapper, CoreError *error);

/* The medium taken out (the cartridge's RAM kept first: front_flush_save), the machine
 * switched on again. False (the medium still in) if the RAM cannot be kept. */
bool front_eject(Front *front, SmsMedium medium, CoreError *error);

/* The cartridge's RAM, if its program has used it, written to config/sms51/saves/NAME.sav
 * (NAME the ROM's file name without its extension), from where it is read when the
 * cartridge is inserted (17 §5). False with why in `error`. */
bool front_flush_save(Front *front, CoreError *error);

/* The front end's memory freed (after front_flush_save). */
void front_fini(Front *front);

/* The cartridge with another mapper (reopened from its ROM), the machine switched on again;
 * false if it cannot have it. */
bool front_set_mapper(Front *front, SmsMapper mapper, CoreError *error);

/* Whether sms51 opens a file of this name (EmuOpenableFn, for the ZIP archives' files). */
bool front_openable(CoreStr name);

/* What the title says: the cartridge ("name (Sega, guessed)"), the card, or the model. */
void front_describe(const Front *front, CoreStrBuf *out);

/* Headless: runs --seconds (or to --screenshot-at), prints what is in, saves the screenshot;
 * the exit status. */
int run_headless(Front *front);

/* The controllers (Options ▸ Input..., config/sms51/input.json): pads 1 and 2 (up, down,
 * left, right, button 1, button 2) and the console's Pause. By default the arrows pad 1's
 * directions, S its button 1, A its button 2 (Gearsystem's keys); the keypad's 8, 2, 4, 6
 * pad 2's directions, 0 and . its buttons; Return Pause; the first gamepad pad 1 (its D-pad
 * and left stick, A and B, Start Pause), the second pad 2. A port with the Light Phaser is
 * not a pad's. */
extern const EmuController SMS_CONTROLLERS[];
#define SMS_CONTROLLER_COUNT 3

/* A host key by position (plat's scancode) to the controllers. */
void front_key(Front *front, unsigned scancode, bool down);

/* The Light Phaser into port `port` (0, 1), or -1: pads in both. */
void front_set_phaser(Front *front, int port);

/* The pointer over the picture's pixel (x, y) (-1: off it): the Light Phaser's aim; its
 * buttons (bit 0 the left): the left its trigger. */
void front_point(Front *front, int x, int y);
void front_buttons(Front *front, unsigned buttons);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The last complete picture: TMS_PICTURE_WIDTH x the VDP's height, 0x00RRGGBB, `stride`
 * pixels a row. */
void front_render(const Front *front, uint32_t *pixels, int stride);

/* The last complete picture as a PNG (front_render's). */
bool front_save_picture(const Front *front, const char *path, CoreError *error);

/* ---- Debugging (D-050) -------------------------------------------------------- */

/* The machine served to the debugger (emu_debug_start: --entry), the medium's file name the
 * module; false (why on stderr) if it cannot. */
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

#endif /* APPS_SMS51_APP_SMS51_H */
