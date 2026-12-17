/*
 * apps/ride-cpc/app/ride_cpc.h - The CPC emulator's front end, a library
 * (cpcapp) that its program (apps/ride-cpc/main.c: the options) links.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing,
 * audio and pictures of emu/front) and, unless it runs headless, an
 * EmuWindow (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_CPC_APP_RIDE_CPC_H
#define APPS_RIDE_CPC_APP_RIDE_CPC_H

#include "emu/cpc/cpc_debug.h"
#include "emu/cpc/cpc_machine.h"
#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"

CORE_EXTERN_C_BEGIN

/* The settings (D-135; data/emulators/ride-cpc.json describes them): the model (--machine), the
 * CRTC's type (--crtc: model, the model's, or 0-4), fast load (--fast-load), the drive Disk's
 * commands act on (the menus'). The monitor (a green one too) is the window's (View ▸
 * Monitor). */
enum { CPC_SET_MACHINE, CPC_SET_CRTC, CPC_SET_FAST_LOAD, CPC_SET_DRIVE, CPC_SETTING_COUNT };
extern const char *const CPC_SETTING_IDS[CPC_SETTING_COUNT];

typedef struct Options {
    EmuOptions      common;      /* --headless, --screenshot, ... (emu_front.h) */
    EmuUi           ui;          /* the description, the settings' values (D-135) */
    const char     *rom_dir;     /* NULL: <program dir>/data/cpc */
    double          seconds;     /* headless: how long the machine runs */
    const char     *file;        /* a snapshot or a tape; NULL: BASIC */
    bool            auto_load;   /* a tape: typed what loads it when BASIC is ready */
    const char     *csl;         /* --csl: a CSL script run headless */
    const char     *csl_screenshots;   /* --csl-screenshots: where its screenshots go */
    long            entry;       /* debugging: where the program starts (-1: none) */
} Options;

/* The joysticks (Options ▸ Input..., config/ride-cpc/input.json): joystick 1 (row 9 of the
 * keyboard's matrix) and joystick 2 (keys 6, 5, R, T, G and F of row 6, as the CPC wires
 * it), each up, down, left, right, fire 1 and fire 2. By default no key (the arrows are the
 * CPC's cursor keys), the first gamepad joystick 1 (its D-pad and left stick, A fire 1, B
 * fire 2), the second joystick 2. */
enum { CPC_JOYSTICK_1, CPC_JOYSTICK_2, CPC_CONTROLLER_COUNT };
extern const EmuController CPC_CONTROLLERS[CPC_CONTROLLER_COUNT];

/* The running emulator. */
typedef struct Front {
    const Options *o;
    CpcMachine    *m;
    unsigned       crtc;         /* the CRTC type the machines are made with */
    bool           tape_traps;   /* fast load (cpc_machine_set_tape_traps), kept for another
                                  * model */
    EmuAudio      *audio;        /* NULL headless, muted, or without a device */
    char          *input;        /* --input, "\n" as '\r' */
    char           name[80];     /* the file's name, or "" */
    EmuDiskFiles   disks;        /* where each drive's disk is written back */
    uint64_t       pictures;     /* the machine's pictures when last drawn */
    EmuTime        ready;        /* when BASIC takes keys after the machine's power on */
    uint8_t        held[CPC_KEY_COUNT];   /* host keys and joysticks holding each CPC key */
    EmuInput      *controllers; /* the joysticks (D-112) */
    uint32_t       joystick[CPC_CONTROLLER_COUNT];   /* what each holds, as last given */
    RdpServer     *server;      /* NULL unless debugging */
    CpcDebug      *debug;
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* Makes the machine of `model` with the front's CRTC type (powered on, its
 * ROMs from --rom-dir or data/cpc/), replacing the one there was. False
 * with why in `error` (a ROM missing: the old machine stays). */
/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* The front end's end (after front_flush_disks): the machine, the joysticks, the disks'
 * files, --input. */
void front_fini(Front *front);

bool front_make_machine(Front *front, const CpcModel *model, CoreError *error);

/* Types `text` once BASIC is ready after power on (at once if it is). */
void front_type_at_boot(Front *front, const char *text);

/* Runs the machine, as fast as it can, until BASIC is ready after power on. */
void front_run_to_boot(Front *front);

/* Opens a snapshot (.sna: in a machine of its model and CRTC type, made
 * when they differ, as it was saved), a tape (.cdt, .tzx: in the deck,
 * PLAY down; it turns when the firmware starts the motor) or a disk
 * (.dsk: in drive A, as front_insert_disk), by its extension; or a ZIP
 * archive (by its content) of them: its file `entry` (NULL: the first one
 * ride-cpc opens; a disk from an archive is not written back). With
 * `auto_load`, a tape's first program runs: a binary file started at once
 * as RUN" would once loaded (BASIC's prompt reached at full speed,
 * cpc_machine_start_tape_program; the program loads its other files as
 * the tape plays, at once with fast load), any other loaded by the model's
 * keys typed (RUN" and
 * a key; |TAPE first on the 6128); a disk's program (DISC, the commercial
 * disks' convention, or its first program: cpc_amsdos_program) likewise:
 * binary code started at once (cpc_machine_start_disk_program), any other
 * run by RUN" typed.
 * `type`, if not NULL or "", is typed after: at once after a snapshot or a
 * program started. False with why in `error`. */
bool front_open(Front *front, const char *path, const char *entry, bool auto_load,
                const char *type, CoreError *error);

/* Whether ride-cpc opens a file of this name (a snapshot, a tape, a disk: EmuOpenableFn, for
 * the ZIP archives' files). */
bool front_openable(CoreStr name);

/* ---- Disks ---------------------------------------------------------------------- */

/* A disk image (.dsk, or the file `entry` of a ZIP archive: NULL, the
 * first) into drive `drive` (0 A, 1 B): the 6128 made first
 * on a 464; the drive's disk before written back. Its changes are written
 * back to its file when it is ejected or another goes in, the machine is
 * made again without drives, or ride-cpc ends (front_flush_disks), as a real
 * disk keeps them. False with why in `error`. */
bool front_insert_disk(Front *front, unsigned drive, const char *path, const char *entry,
                       CoreError *error);

/* Drive `drive`'s disk written back (if changed) and taken out; false
 * (the disk still in) if it cannot be written. */
bool front_eject_disk(Front *front, unsigned drive, CoreError *error);

/* Drive `drive`'s disk saved at `path` (.dsk), written back there from then on. */
bool front_save_disk(Front *front, unsigned drive, const char *path, CoreError *error);

/* Every changed disk written back; false with the first failure in
 * `error` (the others are still written). */
bool front_flush_disks(Front *front, CoreError *error);

/* Forgets the disks' files (ride-cpc's end, after front_flush_disks). */
void front_close_disks(Front *front);

/* Saves the machine as an SNA snapshot (version 3). */
bool front_save(Front *front, const char *path, CoreError *error);

/* Headless: runs --seconds (or to --screenshot-at), prints the screen's
 * text, saves the screenshot; the exit status. */
int run_headless(Front *front);

/* A host key by position (plat's scancode), as the CPC's keyboard lies:
 * letters, digits and the keys around them where the CPC has them (- ^
 * @ [ : ; ] , . / \), Return and the keypad's Enter, Space, either Shift,
 * Left Ctrl as CONTROL, Caps Lock, Tab, Esc, Backspace as DEL, Delete as
 * CLR, Insert and Left Alt as COPY, the arrows as the cursor keys, the
 * keypad's digits and point as f0-f9 and f. A CPC key is down while any
 * host key holds it. */
void front_key(Front *front, unsigned scancode, bool down);

/* Fast load on for this machine and the next ones (Tape > Fast load). */
void front_set_tape_traps(Front *front, bool on);

/* With fast load, a program loading (typed in, the tape turning): the window runs at full
 * speed meanwhile. */
CORE_INLINE bool front_loading(const Front *front)
{
    return front->tape_traps && cpc_machine_loading(front->m);
}

/* The picture when a new one is complete (false: none since the last). */
bool front_picture_due(Front *front);

/* The last complete picture, a row a half line as a monitor shows it:
 * CPC_PICTURE_WIDTH x FRONT_PICTURE_HEIGHT, 0x00RRGGBB, `stride` pixels a
 * row. */
#define FRONT_PICTURE_HEIGHT CPC_PICTURE_HEIGHT
void front_render(const Front *front, uint32_t *pixels, int stride);

/* The last complete picture as a PNG (front_render's). */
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

/* ---- csl.c ------------------------------------------------------------------- */

/* Runs CSL script `path` (Longshot's Cpc Script Language 1.5) on the
 * machine, headless: its keys, waits (emulated µs; wait_driveonoff,
 * wait_vsyncoffon, wait_ssm), media (disks, tapes, snapshots), resets,
 * CRTC types and models (0: 464, 2: 6128), screenshots (PNG) and
 * snapshots, csl_load. While it runs, the SSM codes a program sends
 * (ED LL ED HH) take screenshots named RIDE_CPC_<CRTC>_<HHLL>.png (the SSM
 * standard's), FFFE one named by screenshot_name, FFFF a snapshot. Files
 * are looked for in the script's folder unless a *_dir says; screenshots
 * go to `screenshots` if not NULL. The Gate Array's models, memory
 * expansions and other ROMs (gate_array, memory_exp, rom_dir, rom_config)
 * are refused, as the standard says of what an emulator has not; a wait
 * for an event gives up after 10 emulated minutes. False with the
 * script's name, line, instruction and why in `error`. */
bool csl_run(Front *front, const char *path, const char *screenshots, CoreError *error);

/* ---- window.cpp ------------------------------------------------------------- */

/* Runs the emulator in its window; the exit status. */
int window_run(Front *front);
/* Whether its window starts (headless): its description and its code agree (D-135). */
bool window_check(Front *front);
/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);
/* The command line's value of setting `which` (CPC_SET_*). */
int front_setting(const Options *o, int which);
/* The settings given (the model, the CRTC, the monitor, fast load) put in the front. */
const CpcModel *front_apply_settings(Front *front);

CORE_EXTERN_C_END

#endif /* APPS_RIDE_CPC_APP_RIDE_CPC_H */
