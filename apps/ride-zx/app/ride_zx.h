/*
 * apps/ride-zx/app/ride_zx.h - The Spectrum emulator's front end, a library
 * (zxapp) that its program (apps/ride-zx/main.c: the options) and its tests
 * (tests/unit/ride_zx) link.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing,
 * audio and pictures of emu/front) and, unless it runs headless, an
 * EmuWindow (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_RIDE_ZX_APP_RIDE_ZX_H
#define APPS_RIDE_ZX_APP_RIDE_ZX_H

#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/zx/zx_debug.h"
#include "emu/zx/zx_machine.h"
#include "plat/fs.h"

CORE_EXTERN_C_BEGIN

/* The settings (D-135; data/emulators/ride-zx.json describes them): the model (--machine; a
 * snapshot's own wins), the ROMs (--roms: default, each model's first, or those each model
 * runs that has them), late timings, an issue 2 board (bit 6 of port FEh), the Kempston
 * interface, fast load (standard blocks at once through the ROM), the AY's output, the drive
 * Disk's commands act on (the menus'). */
enum { ZX_SET_MACHINE, ZX_SET_ROMS, ZX_SET_LATE, ZX_SET_ISSUE2, ZX_SET_KEMPSTON, ZX_SET_FAST_LOAD,
       ZX_SET_STEREO, ZX_SET_DRIVE, ZX_SETTING_COUNT };
extern const char *const ZX_SETTING_IDS[ZX_SETTING_COUNT];

typedef struct Options {
    EmuOptions     common;      /* --headless, --debug-port, ... (emu_front.h) */
    EmuUi          ui;          /* the description, the settings' values (D-135) */
    const char    *rom_dir;     /* NULL: <program dir>/data/zx */
    const char    *file;        /* a snapshot, a tape or a disk; NULL: BASIC */
    double         seconds;     /* headless: how long the machine runs */
    bool           auto_load;   /* a tape: typed what loads it when the ROM is ready; a
                                 * disk: TR-DOS started, which runs its "boot" */
    long           entry;       /* debugging: where the program starts (-1: none) */
    const char    *serial_out;  /* --serial-out: the 128K's RS232/MIDI bytes to this file */
    const char    *serial_in;   /* --serial-in: this file's bytes sent to the 128K */
    uint32_t       serial_baud; /* --serial-baud (default 9600) */
} Options;

/* The joysticks (Options ▸ Input..., config/ride-zx/input.json): the Kempston (port 1Fh, with
 * its interface), Sinclair 1 (keys 6-0), Sinclair 2 (keys 1-5) and the cursor joystick
 * (keys 5-8 and 0), each up, down, left, right and fire. By default the arrows and Left Alt
 * the Kempston's (without the interface they are the cursor keys), the first gamepad the
 * Kempston (its D-pad and left stick, A fire), the second Sinclair 1. */
enum { ZX_KEMPSTON, ZX_SINCLAIR_1, ZX_SINCLAIR_2, ZX_CURSOR, ZX_CONTROLLER_COUNT };
extern const EmuController ZX_CONTROLLERS[ZX_CONTROLLER_COUNT];

/* The running emulator. */
typedef struct Front {
    const Options *o;
    ZxMachine     *m;
    bool           issue2;      /* the machine's settings, kept for another model */
    bool           late;
    bool           tape_traps;
    bool           no_detect_loaders;
    bool           kempston;    /* a Kempston interface */
    EmuInput      *controllers; /* the joysticks (D-112) */
    uint32_t       joystick[ZX_CONTROLLER_COUNT];   /* what each holds, as last given */
    AyStereo       stereo;
    ZxRoms         roms;        /* the ROMs chosen: each model runs them if it has them, else
                                 * its own first (ZX_ROMS_COUNT: always its first) */
    uint8_t       *tape;        /* the tape in the player (a copy), NULL: none */
    size_t         tape_size;
    const ZxBasic81 *tape_basic;      /* the tape is a program of this BASIC (D-146: .p, .o),
                                       * named tape_name; NULL: a tape */
    char           tape_name[64];
    EmuDiskFiles   disks;        /* where each drive's disk is written back */
    EmuAudio      *audio;       /* NULL headless, muted, or without a device */
    RdpServer     *server;      /* NULL unless debugging */
    ZxDebug       *debug;
    char          *input;       /* --input, "\n" as '\r' */
    char           name[80];    /* the file's name, or "" */
    uint32_t       picture_frames;    /* the ULA's frame count when last looked at */
    uint64_t       picture_changes;
    unsigned       picture_flash;
    bool           picture_dirty;     /* draw after the next frame too */
    uint8_t        held[ZX_KEY_COUNT];   /* host keys holding each Spectrum key */
    PlatFile      *serial_out;  /* --serial-out, open */
    bool           serial_failed;     /* a write to it failed (said once) */
    uint8_t       *serial_in;   /* --serial-in's bytes */
    size_t         serial_in_size;
    size_t         serial_left; /* the last bytes of them no machine has sent yet */
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* Makes the machine of `model` (powered on, its ROMs from --rom-dir or
 * data/zx/, the front's settings and tape), replacing the one there was.
 * False with why in `error` (a ROM missing: the old machine stays). */
/* A front end of options `o`, empty: no machine yet (front_make_machine). */
void front_init(Front *front, const Options *o);

/* The description read and checked against the program (false and why: a file missing). */
bool front_load_ui(EmuUi *ui, CoreError *error);
/* The command line's value of setting `which` (ZX_SET_*): a toggle's 0 or 1, a choice's id. */
int         front_setting(const Options *o, int which);
const char *front_setting_id(const Options *o, int which);
/* The settings given put in the front (its model returned; NULL and why: ROMs it runs not). */
const ZxModel *front_apply_settings(Front *front, CoreError *error);

bool front_make_machine(Front *front, const ZxModel *model, CoreError *error);

/* The serial device of --serial-out and --serial-in (a 128K's RS232/MIDI
 * socket): the files opened and read. False with why in `error`. The
 * machines front_make_machine makes then have it attached, the bytes not
 * sent yet carried to the next. */
bool front_open_serial(Front *front, CoreError *error);
void front_close_serial(Front *front);

/* The settings kept across models, applied to the machine now. */
void front_set_issue2(Front *front, bool on);
void front_set_late(Front *front, bool on);
void front_set_tape_traps(Front *front, bool on);
void front_set_stereo(Front *front, AyStereo stereo);
void front_set_detect_loaders(Front *front, bool on);
void front_set_kempston(Front *front, bool on);
void front_eject(Front *front);

/* The ROMs `model` runs for the front: the chosen ones if it has them, else its first. */
const ZxRomSet *front_rom_set(const Front *front, const ZxModel *model);

/* Other ROMs (D-070): the machine is made again with them (powered on, as
 * a real one has its ROMs changed). False with why when the model runs
 * no such ROMs or a file is missing (the machine stays). */
bool front_set_roms(Front *front, ZxRoms roms, CoreError *error);

/* Opens a snapshot (.sna, .z80, .szx: the machine as it was saved, in a new
 * machine when it is of another model), a tape (.tap, .tzx: put in the
 * player, stopped; it loads when a program asks, LOAD "" typed by the
 * user, and the machine is not touched) or a disk (.trd, .scl, .fdi, .udi,
 * .td0: in drive A, as front_insert_disk), by its name; or a ZIP archive (by its content) of
 * them: its file `entry` (NULL: the first one ride-zx opens). `type` is
 * typed after the snapshot loads, or for a tape when the ROM is ready
 * after power on; NULL or "": nothing. With `auto_load` a tape is loaded
 * (what loads it on the model, its tape_keys, is typed first) and a disk
 * booted (zx_machine_boot_dos: TR-DOS runs its "boot"). False with why
 * in `error`. */
bool front_open(Front *front, const char *path, const char *entry, const char *type,
                bool auto_load, CoreError *error);

/* Whether ride-zx opens a file of this name (a snapshot, a tape, a disk: EmuOpenableFn, for
 * the ZIP archives' files). */
bool front_openable(CoreStr name);

/* Types `text` when the ROM is ready after power on. */
void front_type_at_boot(Front *front, const char *text);

/* Saves a snapshot, its format by the extension. */
bool front_save(Front *front, const char *path, CoreError *error);

/* ---- Disks (D-060's Pentagon steps 2-3) --------------------------------------- */

/* A disk image (.trd, .scl, .fdi, .udi, .td0, or a ZIP archive's file
 * `entry`) into drive `drive` (0-3, A-D): the Pentagon made first when
 * the machine has no Beta 128; the drive's disk before written back. Its
 * changes are written back to its file (in its format) when it is
 * ejected or another goes in, the model changes to one without disks, or
 * ride-zx ends (front_flush_disks), as a real disk keeps them; a disk from
 * an archive keeps them only by Save as (front_save_disk). False with why
 * in `error`. */
bool front_insert_disk(Front *front, unsigned drive, const char *path, const char *entry,
                       CoreError *error);

/* Drive `drive`'s disk written back (if changed) and taken out; false
 * (the disk still in) if it cannot be written. */
bool front_eject_disk(Front *front, unsigned drive, CoreError *error);

/* Drive `drive`'s disk saved at `path`, in the format its extension gives,
 * which it is written back to from then on. */
bool front_save_disk(Front *front, unsigned drive, const char *path, CoreError *error);

/* Every changed disk written back to its file; false with the first
 * failure in `error` (the others are still written). */
bool front_flush_disks(Front *front, CoreError *error);

/* Forgets the disks' files (ride-zx's end, after front_flush_disks). */
void front_close_disks(Front *front);

/* The front end's end (after front_flush_disks): the machine, the joysticks, the serial
 * files, the tape, --input, the disks' files. */
void front_fini(Front *front);

/* ---- The screen's keyboard and picture (the window's and the IDE's) ---------------- */

/* A host key by position (plat's scancode): letters, digits, Enter and Space are the
 * Spectrum's; Left Shift is CAPS SHIFT; Right Shift and Left Ctrl are SYMBOL SHIFT;
 * Backspace is DELETE (CAPS SHIFT + 0) and the arrows CAPS SHIFT + 5-8, as the Spectrum+ has
 * them; a key mapped to an enabled joystick is the joystick's (ZX_CONTROLLERS). A Spectrum
 * key is down while any host key or joystick holds it. */
void front_key(Front *front, unsigned scancode, bool down);
/* The IDE's keys (RdpInputFn; the Spectrum has no mouse). */
void front_input(void *front, const RdpInput *input);
/* After each frame, whether the picture is to be drawn: it changed in that frame or in the
 * one before (a change drawn halfway is finished by the next frame), or FLASH swapped. */
bool front_picture_due(Front *front);

/* Runs headless for --seconds, then prints the screen as text on stdout
 * (and saves --screenshot); the exit status. */
int run_headless(Front *front);

/* Debugging (D-050): listens, says "ride-zx: debug port N" on stderr and,
 * with --entry, runs to the program's first instruction, where the
 * debugger finds it (else it is stopped where it is). False (why on
 * stderr) if it cannot. */
bool debug_start(Front *front);
void debug_end(Front *front);
/* Serves the debugger with the picture in the IDE's screen (--screen); false (why on stderr)
 * if it is not one. */
bool run_integrated(Front *front);

/* The machine's picture at its own size (352x296) as a PNG image. */
bool save_picture(ZxMachine *machine, const char *path);

/* ---- window.cpp ------------------------------------------------------------ */

/* Runs the machine (or serves the debugger) in the emulator's window; the
 * exit status. */
int window_run(Front *front);

CORE_EXTERN_C_END

#if defined(__cplusplus)
class EmuWindow;
/* The emulator's window application, made and not run (window_run runs
 * one; tests start it headless and drive its commands). */
EmuWindow *window_create(Front *front);
/* Whether its window starts (headless): its description and its code agree (D-135). */
bool window_check(Front *front);
#endif

#endif /* APPS_RIDE_ZX_APP_RIDE_ZX_H */
