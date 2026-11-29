/*
 * apps/zx51/app/zx51.h - The Spectrum emulator's front end, a library
 * (zx51app) that its program (apps/zx51/main.c: the options) and its tests
 * (tests/unit/zx51) link.
 *
 * The emulator is the machine and its running (C99: run.c; the pacing,
 * audio and pictures of emu/front) and, unless it runs headless, an
 * EmuWindow (C++98: window.cpp, D-051): its window, menus and the screen.
 */
#ifndef APPS_ZX51_APP_ZX51_H
#define APPS_ZX51_APP_ZX51_H

#include "emu/front/emu_front.h"
#include "emu/zx/zx_debug.h"
#include "emu/zx/zx_machine.h"
#include "plat/fs.h"

CORE_EXTERN_C_BEGIN

typedef struct Options {
    EmuOptions     common;      /* --headless, --debug-port, ... (emu_front.h) */
    const ZxModel *model;       /* --machine (a snapshot's own wins) */
    const char    *rom_dir;     /* NULL: <program dir>/data/zx */
    ZxRoms         roms;        /* --roms (roms_given): the ROMs each model runs that has them */
    bool           roms_given;
    const char    *file;        /* a snapshot, a tape or a disk; NULL: BASIC */
    double         seconds;     /* headless: how long the machine runs */
    bool           slow_load;   /* tapes as pulses only, no fast load */
    bool           auto_load;   /* a tape: typed what loads it when the ROM is ready; a
                                 * disk: TR-DOS started, which runs its "boot" */
    bool           issue2;      /* an issue 2 board (bit 6 of port FEh) */
    bool           late;        /* late timings */
    bool           kempston;    /* --kempston */
    ZxAyStereo     stereo;      /* the AY's output */
    long           entry;       /* debugging: where the program starts (-1: none) */
    const char    *serial_out;  /* --serial-out: the 128K's RS232/MIDI bytes to this file */
    const char    *serial_in;   /* --serial-in: this file's bytes sent to the 128K */
    uint32_t       serial_baud; /* --serial-baud (default 9600) */
} Options;

/* The running emulator. */
typedef struct Front {
    const Options *o;
    ZxMachine     *m;
    bool           issue2;      /* the machine's settings, kept for another model */
    bool           late;
    bool           tape_traps;
    bool           no_detect_loaders;
    bool           kempston;    /* a Kempston interface, the arrows and Left Alt its joystick */
    ZxAyStereo     stereo;
    ZxRoms         roms;        /* the ROMs chosen: each model runs them if it has them, else
                                 * its own first */
    uint8_t       *tape;        /* the tape in the player (a copy), NULL: none */
    size_t         tape_size;
    char          *disk_path[ZX_MAX_DRIVES];   /* the file each drive's disk is written back
                                               * to (NULL: none, or from an archive) */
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
void front_set_stereo(Front *front, ZxAyStereo stereo);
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
 * them: its file `entry` (NULL: the first one zx51 opens). `type` is
 * typed after the snapshot loads, or for a tape when the ROM is ready
 * after power on; NULL or "": nothing. With `auto_load` a tape is loaded
 * (what loads it on the model, its tape_keys, is typed first) and a disk
 * booted (zx_machine_boot_dos: TR-DOS runs its "boot"). False with why
 * in `error`. */
bool front_open(Front *front, const char *path, const char *entry, const char *type,
                bool auto_load, CoreError *error);

/* The files of the ZIP archive at `path` that zx51 opens (snapshots and
 * tapes, by name; not folders), in the archive's order: `fn` is called
 * with each one's name in it. False with why in `error` (not a ZIP
 * archive, damaged, none of them in it). */
typedef void (*FrontFileFn)(void *user, const char *name);
bool front_zip_files(const char *path, FrontFileFn fn, void *user, CoreError *error);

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
 * zx51 ends (front_flush_disks), as a real disk keeps them; a disk from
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

/* Forgets the disks' files (zx51's end, after front_flush_disks). */
void front_close_disks(Front *front);

/* ---- The screen's keyboard and picture (the window's and the IDE's) ---------------- */

/* A host key by position (plat's scancode): letters, digits, Enter and Space are the
 * Spectrum's; Left Shift is CAPS SHIFT; Right Shift and Left Ctrl are SYMBOL SHIFT;
 * Backspace is DELETE (CAPS SHIFT + 0) and the arrows CAPS SHIFT + 5-8, as the Spectrum+ has
 * them; with a Kempston joystick the arrows move it and Left Alt fires. A Spectrum key is
 * down while any host key holds it. */
void front_key(Front *front, unsigned scancode, bool down);
/* The IDE's keys (RdpInputFn; the Spectrum has no mouse). */
void front_input(void *front, const RdpInput *input);
/* After each frame, whether the picture is to be drawn: it changed in that frame or in the
 * one before (a change drawn halfway is finished by the next frame), or FLASH swapped. */
bool front_picture_due(Front *front);

/* Runs headless for --seconds, then prints the screen as text on stdout
 * (and saves --screenshot); the exit status. */
int run_headless(Front *front);

/* Debugging (D-050): listens, says "zx51: debug port N" on stderr and,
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
#endif

#endif /* APPS_ZX51_APP_ZX51_H */
