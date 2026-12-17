/*
 * apps/ride-sms/app/ride_sms.h - The Master System emulator's front end, a
 * library (smsapp) that its program (apps/ride-sms/main.c: the options)
 * links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing,
 * audio and pictures of emu/front) and, unless it runs headless, an
 * EmuWindow (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_SMS_APP_RIDE_SMS_H
#define APPS_RIDE_SMS_APP_RIDE_SMS_H

#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/sms/sms_debug.h"
#include "emu/sms/sms_machine.h"

CORE_EXTERN_C_BEGIN

/* The settings (D-135; data/emulators/ride-sms.json describes them): the model (--machine), the
 * BIOS (--bios: the machine boots through its BIOS), the Light Phaser's port (--phaser none,
 * 1, 2), an SC-3000's pads on the host's keys too (--joystick), a ColecoVision's Super Game
 * Module (--sgm); the cartridge's mapper (--mapper, auto: guessed). SMS_SETTING_IDS names
 * them; the lists of the description's values: the models and the mappers. */
enum {
    SMS_SET_MACHINE,
    SMS_SET_BIOS,
    SMS_SET_PHASER,
    SMS_SET_JOYSTICK,
    SMS_SET_SGM,
    SMS_SET_MAPPER,
    SMS_SETTING_COUNT
};
extern const char *const SMS_SETTING_IDS[SMS_SETTING_COUNT];
extern const EmuValues SMS_VALUES[2];
/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);

/* The mapper setting's value ("auto", "sega") as a mapper (SMS_MAPPER_GUESS: guessed), and
 * back. */
SmsMapper   front_mapper_of(const char *value);
const char *front_mapper_id(SmsMapper mapper);

typedef struct Options {
    EmuOptions      common;      /* --headless, --screenshot, ... (emu_front.h) */
    EmuUi           ui;          /* the description, the settings' values (D-135) */
    double          seconds;     /* headless: how long the machine runs */
    bool            card;        /* --card: the file is a card */
    const char     *rom_dir;     /* --rom-dir; NULL: config/ride-sms/roms */
    long            entry;       /* debugging: where the program starts (-1: none) */
    const char     *file;        /* a cartridge (or a card); NULL: none */
} Options;

/* The command line's value of setting `which` (SMS_SET_*): a toggle's 0 or 1, a choice's index,
 * or its id. */
int         front_setting(const Options *o, int which);
const char *front_setting_id(const Options *o, int which);

/* The running emulator. */
typedef struct Front {
    const Options *o;
    SmsMachine    *m;
    EmuAudio      *audio;        /* NULL headless, muted, or without a device */
    char           name[SMS_MEDIA][80];   /* each medium's file name, or "" */
    char          *save_path;    /* where the cartridge's RAM is kept, or NULL (none) */
    EmuTapeFile    tape_file;    /* the SC-3000's tape: its name, where what is saved goes */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    uint8_t        pad[SMS_PADS];   /* each pad's SMS_PAD_* held */
    uint16_t       keypad[SMS_PADS];   /* each ColecoVision keypad's SMS_KEYPAD_* held */
    bool           sgm;          /* a ColecoVision's Super Game Module plugged in (front_set_sgm) */
    EmuInput      *controllers;  /* the pads and the Pause button (D-112) */
    int            phaser;       /* the Light Phaser's port (0, 1), or -1 */
    bool           joystick;     /* an SC-3000's pads on the host's keys too (front_set_joystick) */
    uint8_t        held[SMS_KEY_COUNT];   /* the SC-3000's keys: the host keys holding each */
    bool           bios;         /* the machine boots through its BIOS (front_make_machine) */
    RdpServer     *server;       /* NULL unless debugging */
    SmsDebug      *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* Makes the machine of `model`, switched on, with the media of the one there was (a card
 * left out on a model without the slot) and, with front->bios, the model's BIOS: the first
 * file by name in --rom-dir or config/ride-sms/roms that is one of its dumps (by SHA-1). False
 * with why in `error` (no such BIOS: the old machine stays). A ColecoVision's BIOS is always
 * looked for; without it the machine boots without (sms_machine.h). */
bool front_make_machine(Front *front, const SmsModel *model, CoreError *error);

/* Opens a ROM (.sms, .gg, .sg, .sc, .col; .bin with a Master System's or Game Gear's header) or a
 * ZIP archive of one (its file `entry`; NULL: the first) as `medium`,
 * a cartridge with `mapper` (SMS_MAPPER_GUESS: guessed, sms_cart_guess) or a card (no
 * mapper), and switches the machine on again, as one must; a cartridge's RAM read from its
 * save (front_flush_save), the cartridge there before kept first. False with why in `error`
 * (a card on a model without the slot, a save not of the mapper's size). A tape (.bit, .tzx)
 * goes into the deck instead (front_open_tape). */
bool front_open(Front *front, SmsMedium medium, const char *path, const char *entry,
                SmsMapper mapper, CoreError *error);

/* The medium taken out (the cartridge's RAM kept first: front_flush_save), the machine
 * switched on again. False (the medium still in) if the RAM cannot be kept. */
bool front_eject(Front *front, SmsMedium medium, CoreError *error);

/* The cartridge's RAM, if its program has used it, written to config/ride-sms/saves/NAME.sav
 * (NAME the ROM's file name without its extension), from where it is read when the
 * cartridge is inserted (17 §5). False with why in `error`. */
bool front_flush_save(Front *front, CoreError *error);

/* ---- The SC-3000's tape (D-122) ---- */

/* A tape (.bit, .tzx, or a ZIP archive's) into the deck, stopped at its start; the machine an
 * SC-3000 first if it is not one. What is saved on a BIT tape goes after its bits and back to
 * its file (front_flush_tape; not an archive's). False with why in `error`. */
bool front_open_tape(Front *front, const char *path, const char *entry, CoreError *error);

/* A blank tape (an empty BIT file at `path`, made) into the deck. */
bool front_new_tape(Front *front, const char *path, CoreError *error);

/* The tape (a BIT one, or blank) written at `path`, its file from then on. */
bool front_save_tape(Front *front, const char *path, CoreError *error);

/* What was saved on the tape written back to its file. */
bool front_flush_tape(Front *front, CoreError *error);

/* The tape taken out (written back first). */
bool front_eject_tape(Front *front, CoreError *error);

/* The front end's memory freed (after front_flush_save). */
void front_fini(Front *front);

/* The cartridge with another mapper (reopened from its ROM), the machine switched on again;
 * false if it cannot have it. */
bool front_set_mapper(Front *front, SmsMapper mapper, CoreError *error);

/* Whether ride-sms opens a file of this name (EmuOpenableFn, for the ZIP archives' files). */
bool front_openable(CoreStr name);

/* What the title says: the cartridge ("name (Sega, guessed)"), the card, the tape, or the
 * model. */
void front_describe(const Front *front, CoreStrBuf *out);

/* Headless: runs --seconds (or to --screenshot-at), prints what is in, saves the screenshot;
 * the exit status. */
int run_headless(Front *front);

/* The controllers (Options ▸ Input..., config/ride-sms/input.json): pads 1 and 2 (up, down,
 * left, right, button 1, button 2; a ColecoVision's left and right buttons), the console's
 * Pause (the Game Gear's Start; its pad is pad 1) and a ColecoVision's keypads 1 and 2 (0-9,
 * *, #). By default the arrows pad 1's directions, Z its button 1, X its button 2; the
 * keypad's 8, 2, 4, 6 pad 2's directions, 0 and . its buttons; Return Pause; the keys 0-9,
 * - and = keypad 1's; the first gamepad pad 1 (its D-pad and left stick, A and B, Start
 * Pause), the second pad 2. A port with the Light Phaser is not a pad's. */
extern const EmuController SMS_CONTROLLERS[];
#define SMS_CONTROLLER_COUNT 5
#define SMS_CONTROLLER_CONSOLE 2   /* after the pads; the keypads after it */
#define SMS_CONTROLLER_KEYPAD1 3

/* A host key by position (plat's scancode) to the controllers; an SC-3000's to its keyboard
 * (by position, the US layout's; F10 its RESET key), the controllers' keys off but, with
 * front_set_joystick, the pads'. */
void front_key(Front *front, unsigned scancode, bool down);

/* Whether an SC-3000's pads take the host's keys too (their keys before the keyboard's). */
void front_set_joystick(Front *front, bool on);

/* A ColecoVision's Super Game Module plugged in or taken out, the machine switched on again. */
void front_set_sgm(Front *front, bool on);

/* The Light Phaser into port `port` (0, 1), or -1: pads in both. */
void front_set_phaser(Front *front, int port);

/* The pointer over the picture's pixel (x, y) (-1: off it): the Light Phaser's aim; its
 * buttons (bit 0 the left): the left its trigger. */
void front_point(Front *front, int x, int y);
void front_buttons(Front *front, unsigned buttons);

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The picture's size: what the screen shows (sms_machine_screen_size: the whole picture, a Game
 * Gear's LCD). */
void front_picture_size(const Front *front, unsigned *width, unsigned *height);

/* The last complete picture, as the screen shows it (front_picture_size), 0x00RRGGBB,
 * `stride` pixels a row. */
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
/* Whether its window starts (headless): its description and its code agree (D-135). */
bool window_check(Front *front);

CORE_EXTERN_C_END

#endif /* APPS_RIDE_SMS_APP_RIDE_SMS_H */
