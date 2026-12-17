/*
 * emu/front/emu_front.h - What an emulator program's front end shares
 * (ride-dos, ride-zx; 07 §3, 02 §7): emulated time paced by the host's clock,
 * the machine's sound to the host's audio device, pictures saved as PNG.
 *
 * Also: the options every emulator program takes, exit statuses, and
 * serving a machine to the debugger (D-050).
 *
 * Library `emufront` (C99): machine-independent; it knows EmuTime,
 * EmuSound and the debug protocol's target, not the machines.
 */
#ifndef EMU_FRONT_EMU_FRONT_H
#define EMU_FRONT_EMU_FRONT_H

#include "core/arena.h"
#include "core/json.h"
#include "core/str.h"
#include "emu/common/emu_clock.h"
#include "emu/common/emu_sound.h"
#include "rdp/rdp_screen.h"
#include "rdp/rdp_server.h"

CORE_EXTERN_C_BEGIN

/* Exit statuses besides a program's own. */
#define EMU_EXIT_LIMIT  124   /* a time limit was reached */
#define EMU_EXIT_FAILED 125   /* it cannot run (the reason on stderr) */

/* ---- Options ------------------------------------------------------------------ */

/* What every emulator program takes (07 §9):
 *   --headless          no window
 *   --timeout N         headless: host seconds allowed (default 60)
 *   --unlimited         in the window: as fast as possible, not real time
 *   --mute              in the window: no sound
 *   --style NAME        the window's style: retro (default) or modern
 *   --input TEXT        keys typed as it runs ("\n" is Enter)
 *   --debug-port N      serve the RIDE51 debug protocol on 127.0.0.1:N (0:
 *                       a port the system chooses); the first line on
 *                       stderr says "<program>: debug port N"
 *   --debug-token TEXT  the token a debugger must give
 *   --screenshot FILE   save the window (headless: the machine's picture)
 *                       as a PNG image after --screenshot-at emulated
 *                       seconds (default 2), then end
 *   --screen HANDLE     in the IDE (D-051's integrated mode): no window; the
 *                       picture goes to the IDE's shared memory HANDLE
 *                       (plat_shared_handle, rdp_screen.h) and the keys and
 *                       mouse come through the debug protocol (INPUT), in
 *                       real time with sound; with --debug-port */
/* ---- The description (D-135) --------------------------------------------------- */

/* What an emulator offers, described once in data/emulators/<program>.json (its own) and
 * common.json (every emulator's): its settings, its commands and its menus. The settings give
 * the command line (a choice's `--id VALUE`, a toggle's `--id` and `--no-id`), the window's
 * menus and the IDE's Run settings; a choice's values are the description's, or a list of the
 * program's (`"values": "models"`, an EmuValues: its ids, the description giving each its
 * label, in the menus' order; the program finds them by id). common.json's settings are the
 * window's (EmuWindow's: the shader), after the program's.
 *
 *   { "settings": [ { "id": "machine", "label": "M&odel", "values": "models",
 *                     "labels": { "sms": "&Master System", ... }, "default": "sms2",
 *                     "restarts": true },
 *                   { "id": "phaser", "label": "Light &Phaser",
 *                     "values": [ [ "none", "&None" ], [ "1", "Port &1" ] ] },
 *                   { "id": "bios", "label": "&BIOS", "restarts": true } ],
 *     "commands": { "cartridge.eject": "&Eject",
 *                   "file.open": { "label": "&Open...", "file": { "mode": "open",
 *                                  "title": "Open", "filters": [ [ "ROMs", "*.sms" ] ],
 *                                  "zip": true } } },
 *     "menus": [ { "label": "&File", "items": [ "file.open", "-", "app.exit" ] },
 *                { "label": "&Machine", "items": [ "machine.pause", "@machine" ] },
 *                "options", "view" ] }
 *
 * A setting with "option": false is the menus' alone (a disk's side: no option, not the IDE's);
 * "ide": false, not the IDE's Run settings (it has its own); "ideDefault" the IDE's default
 * when not the program's (fast-load: on when the IDE runs a program); "help" what it is;
 * "systems" the systems of a program of several it is of (ride-sms's: sms, gg, sg1000,
 * coleco), and a value's system its pair's third item ([ "gg", "&Game Gear", "gg" ]) or its
 * label's ([ "&Game Gear", "gg" ]). A menu's items: a command, "-" a separator, "@id" a setting
 * (a toggle an item, a choice a submenu), { "setting": "id", "inline": true } a choice's values
 * in the menu itself, { "label": "Slot &1", "items": [ ... ] } a submenu, { "submenu": "style",
 * "label": "&Style" } one of the application's; a menu named by a string is one of common.json's
 * "menus", and { "menu": "options", "more": [ ... ] } one with the program's items after its own.
 * A command's "shortcut" as keymaps write it. */

typedef struct EmuChoice {
    const char *id;       /* "sms2" */
    const char *label;    /* "Master System &II" */
    const char *system;   /* the system it is of ("gg": ride-sms's), or NULL */
} EmuChoice;

typedef struct EmuSetting {
    const char      *id;        /* "machine": --machine, the commands setting.machine[.VALUE] */
    const char      *label;
    const EmuChoice *choices;   /* NULL: a toggle */
    int              count;
    int              def;       /* the default's index (a toggle's: 0, off, or "default": true) */
    bool             restarts;  /* a change switches the machine on again */
    bool             option;    /* an option of the command line (and the IDE's) */
    bool             ide;       /* the IDE's Run settings offer it ("ide": false: the IDE has
                                 * its own: a machine its builds take) */
    const char      *help;      /* what it is, for the IDE; NULL: none */
    const CoreJsonValue *systems;   /* the systems it is of (a list), NULL: every one */
    const CoreJsonValue *ide_default;   /* the IDE's default when not the program's, NULL */
    bool             common;    /* common.json's: the window's (EmuWindow), every emulator's */
} EmuSetting;

/* A list of a program's for a choice's values: its i-th id, NULL past the last. */
typedef struct EmuValues {
    const char *name;
    const char *(*id)(int i);
} EmuValues;

#define EMU_SETTINGS_MAX 24

typedef struct EmuUi {
    CoreArena            arena;
    const CoreJsonValue *own;        /* the program's description */
    const CoreJsonValue *common;     /* every emulator's */
    char                 name[64];   /* the program's file, for messages */
    EmuSetting           settings[EMU_SETTINGS_MAX];
    int                  count;
    int                  values[EMU_SETTINGS_MAX];   /* the command line's: a choice's index,
                                                      * a toggle's 0 or 1 */
    bool                 given[EMU_SETTINGS_MAX];    /* on the command line */
} EmuUi;

/* The description of `program` read from data/emulators (a file missing or wrong: false and
 * why); the settings at their defaults. `values`: the program's lists. */
bool emu_ui_load(EmuUi *ui, const char *program, const EmuValues *values, int nvalues,
                 CoreError *err);
/* The same from the files' texts. */
bool emu_ui_parse(EmuUi *ui, const char *name, const char *own, const char *common,
                  const EmuValues *values, int nvalues, CoreError *err);
void emu_ui_fini(EmuUi *ui);
/* The program's settings are exactly `ids` (the ones its code knows; common.json's, the
 * window's, after them); else false and why. */
bool emu_ui_require(const EmuUi *ui, const char *const *ids, int count, CoreError *err);
/* The index of the setting `id` (len bytes), or -1. */
int emu_ui_setting(const EmuUi *ui, const char *id, size_t len);
/* The command line's value of the setting `id` (-1 for none: a zeroed EmuUi's 0). */
int emu_ui_value(const EmuUi *ui, const char *id);
/* A choice's value as its id ("sms2"); NULL: a toggle, none, no such setting. */
const char *emu_ui_value_id(const EmuUi *ui, const char *id);
/* A choice's value's index, or -1. */
int emu_setting_value_index(const EmuSetting *setting, const char *value);
/* A command's description (the program's, else common.json's): a label, or an object; NULL. */
const CoreJsonValue *emu_ui_command(const EmuUi *ui, const char *id);
/* The program's menus; the menu `name` of common.json's; the status bar's commands. */
const CoreJsonValue *emu_ui_menus(const EmuUi *ui);
const CoreJsonValue *emu_ui_common_menu(const EmuUi *ui, const char *name);
const CoreJsonValue *emu_ui_status(const EmuUi *ui);
/* The settings as `program --describe` prints them (JSON, for the IDE, D-135):
 *   { "program": "ride-zx", "settings": [ { "id", "label", "help", "option", "ide",
 *     "restarts", "systems"?, "ideDefault"?, "default", "values"?: [ { "id", "label",
 *     "system"? } ] } ] }
 * a toggle's default true or false, a choice's its value's id. */
void emu_ui_describe(const EmuUi *ui, const char *program, CoreStrBuf *out);
/* With only --describe on the command line: the description printed on stdout, true. */
bool emu_ui_describe_requested(const EmuUi *ui, const char *program, int argc, char **argv);

typedef struct EmuOptions {
    bool        headless;
    bool        unlimited;
    bool        mute;
    double      timeout;
    const char *style;          /* NULL: retro */
    const char *input;
    int         debug_port;     /* -1: no debugging */
    const char *debug_token;
    const char *screenshot;
    double      screenshot_at;
    const char *screen;         /* NULL: none (the window, or headless) */
    EmuUi      *ui;             /* the program's description (D-135), set before parsing;
                                 * NULL: none */
} EmuOptions;

/* An option of a program's own: `set` takes the program's options and the
 * value (NULL when it takes none); false if the value is wrong. */
typedef struct EmuOption {
    const char *name;
    bool        value;
    bool      (*set)(void *options, const char *value);
} EmuOption;

void emu_options_init(EmuOptions *options);

/* Reads the options before the first argument that is not one: each is
 * the program's own (`own`, set on `own_options`), one of its settings (common->ui) or a
 * common one. Returns
 * the index of that argument (argc if none), or -1 on an unknown option or
 * a wrong or missing value. */
int emu_options_parse(int argc, char **argv, EmuOptions *common, const EmuOption *own,
                      size_t own_count, void *own_options);

/* --input's text with "\n" as '\r' (Enter); core_free it. */
char *emu_input_unescape(const char *text);

/* An address in hex ("8000", "8000h"; --entry) into `address`, at most `top`; false if `text`
 * is not one. */
bool emu_parse_address_to(const char *text, long top, long *address);
/* The same for a CPU of 64 KB. */
bool emu_parse_address(const char *text, long *address);

/* ---- Pacing ----------------------------------------------------------------- */

/* Emulated time that follows the host's clock: each turn runs the machine
 * up to where the clock is; after a pause of the host (more than 100 ms
 * behind) it goes on from now instead of rushing. */
typedef struct EmuPace {
    uint64_t hz;         /* master clock ticks a second */
    uint64_t frame;      /* ticks of a frame: how far an unlimited turn runs */
    uint64_t wall;       /* host ns when ... */
    EmuTime  emulated;   /* ... the machine was here */
} EmuPace;

void emu_pace_init(EmuPace *pace, uint64_t hz, uint64_t frame, EmuTime now);
/* From here: after a pause, a stop or a change of speed (time not owed). */
void emu_pace_restart(EmuPace *pace, EmuTime now);
/* Where the machine should be now; unlimited, a frame further. */
EmuTime emu_pace_target(EmuPace *pace, EmuTime now, bool unlimited);
/* Host nanoseconds until the clock reaches the end of the frame `now` is
 * in (0 if it has): when to run again so each frame is shown as soon as
 * it is due, at even intervals. Frames end at `phase` and every frame from
 * it: 0 for a machine whose pictures end on its frames (the Spectrum's);
 * where its last picture ended for one whose pictures end where its
 * program puts them (the CPC's, at the CRTC's VSYNC), so each turn shows
 * one picture and none is skipped. */
uint64_t emu_pace_next_frame_ns(const EmuPace *pace, EmuTime now, EmuTime phase);

/* ---- Audio ------------------------------------------------------------------ */

typedef struct EmuAudio EmuAudio;

/* Sends the machine's sound to the host's device (the sound is turned on);
 * NULL, silent, if there is none (the reason on stderr after `program`).
 * The device's thread keeps the ring near a target fill by playing it at
 * most 0.5% faster or slower, so the two clocks do not drift apart. */
EmuAudio *emu_audio_open(EmuSound *sound, const char *program);
/* Stops the device's thread; before the machine goes. NULL is ignored. */
void      emu_audio_close(EmuAudio *audio);

/* ---- Debugging ---------------------------------------------------------------- */

/* Listens on 127.0.0.1:`port`, says "<program>: debug port N" on stderr
 * and serves `target`, stopped, to the debugger that brings `token`. NULL
 * (why on stderr) if it cannot listen. */
RdpServer *emu_debug_listen(const RdpTarget *target, int port, const char *program,
                            const char *token);

/* Whether the instruction the target stopped before, at the entry's address, is the
 * program's (the memory mapped there its, not another's at the same address). */
typedef bool (*EmuEntryCheck)(void *user);

/* emu_debug_listen, then with `entry` >= 0 the target run to it (an
 * execution breakpoint, up to a minute of emulated time; with `check`, only
 * where check(user) says it is the program's), where the debugger finds it;
 * `module` loaded at address 0 of space `space` (the MODULE event). NULL
 * (why on stderr) if it cannot listen or the program does not reach
 * `entry`. */
RdpServer *emu_debug_start(const RdpTarget *target, const EmuOptions *common,
                           const char *program, long entry, EmuEntryCheck check, void *user,
                           const char *module, uint8_t space);

/* What an emulator does in each of the ways it runs (emu_run); `front` its own. */
typedef struct EmuRunner {
    int        (*headless)(void *front);     /* the exit status */
    int        (*window)(void *front);       /* the exit status */
    bool       (*integrated)(void *front);   /* in the IDE's screen (--screen) */
    RdpServer *(*debug_start)(void *front);  /* NULL: it cannot (why on stderr) */
    void       (*debug_end)(void *front);    /* also after a debug_start that failed */
} EmuRunner;

/* Runs the machine, or serves it to the debugger (--debug-port), headless,
 * in the window or in the IDE's screen; the exit status. */
int emu_run(const EmuOptions *common, const EmuRunner *runner, void *front);
/* Whether the program runs in its window (neither headless nor in the IDE's screen). */
bool emu_windowed(const EmuOptions *common);

/* One turn of serving the debugger: while the target runs, slices up to
 * where `pace` says (`now` gives the machine's time); else waits up to
 * `wait_ms` for requests (and the time stopped is not owed). False once
 * debugging is over. */
bool emu_debug_turn(RdpServer *server, EmuPace *pace, EmuTime (*now)(void *user), void *user,
                    bool unlimited, int wait_ms);

/* ---- The screen in the IDE (D-051's integrated mode) --------------------------- */

typedef struct EmuScreen EmuScreen;

/* The IDE's screen named by --screen; NULL (why on stderr after `program`) if it is not one. */
EmuScreen *emu_screen_open(const char *handle, const char *program);
void       emu_screen_close(EmuScreen *screen);

/* What the integrated run needs of an emulator. */
typedef struct EmuScreenMachine {
    void    *user;
    EmuTime (*now)(void *user);
    /* Where its last picture ended (emu_pace_next_frame_ns's phase), or NULL: on its frames. */
    EmuTime (*picture_at)(void *user);
    /* The machine's picture to the screen if it changed, or `now` (rdp_screen_back, then
     * rdp_screen_publish): true when it published one. */
    bool    (*draw)(void *user, RdpScreenWriter *screen, bool now);
    /* Its controllers (emu_input.h), whose gamepads each turn reads; NULL: none. */
    struct EmuInput *input;
} EmuScreenMachine;

/* Serves the debugger with the machine's picture in the IDE's screen, paced as the window
 * paces it, until debugging is over: each new picture is told to the IDE at once (FRAME);
 * between frames it waits for requests, so the user's keys and mouse are taken the moment
 * they come. When the machine stops (a breakpoint, a step, a pause), its picture is drawn as
 * its memory has it then, also in the middle of a frame: what the program drew up to there. */
void emu_screen_run(EmuScreen *screen, RdpServer *server, EmuPace *pace,
                    const EmuScreenMachine *machine, bool unlimited);

/* ---- Disks ------------------------------------------------------------------- */

/* A disk saved as an image of `format` at `path`, written atomically; no
 * longer modified then. False with why in `error`. (emu_disk.c, with
 * emu/disk: linked only into the emulators with disks.) */
struct Disk;
struct DiskFormat;
bool emu_disk_save(struct Disk *disk, const struct DiskFormat *format, const char *path,
                   CoreError *error);

/* The disks' files: where each drive's disk is written back, as a real disk keeps what is
 * written (emu_disk.c too). `format_of` gives an image's format by its name; `formats` the
 * extensions said when a name has none of them ("(.dsk)"). */
#define EMU_DISK_DRIVES 4
typedef const struct DiskFormat *(*EmuDiskFormatFn)(const char *name);
typedef struct EmuDiskFiles {
    char           *path[EMU_DISK_DRIVES];   /* NULL: not written back (none, or from an
                                              * archive) */
    EmuDiskFormatFn format_of;
    const char     *formats;
} EmuDiskFiles;

/* Drive `drive`'s disk saved at `path`, its file from then on. False with why (naming the
 * drive and the file) in `error`. */
bool emu_disk_save_as(EmuDiskFiles *files, unsigned drive, struct Disk *disk, const char *path,
                      CoreError *error);

/* Drive `drive`'s disk (NULL: no drive) written back to its file if it changed. */
bool emu_disk_flush(EmuDiskFiles *files, unsigned drive, struct Disk *disk, CoreError *error);

/* Drive `drive`'s file (NULL: none). */
void emu_disk_set_file(EmuDiskFiles *files, unsigned drive, const char *path);

/* Every drive's file forgotten. */
void emu_disk_files_close(EmuDiskFiles *files);

/* ---- Tapes ------------------------------------------------------------------- */

/* A tape's file, in a deck that takes what the machine saves (ride-msx's CAS, ride-sms's BIT;
 * emu_tape_file.c): its name for the title, and the file what is saved is written back to,
 * as a real tape keeps it. */
typedef struct EmuTapeFile {
    char  name[80];      /* the file's name, or "" (no tape) */
    char *path;          /* where what is saved goes back, or NULL (none, an archive's, a
                          * kind the machine does not save on) */
} EmuTapeFile;

/* The tape's file: `path` (NULL: none), written back to if `writable`; its name the path's
 * file name, or `name` when not NULL (an archive's entry). */
void emu_tape_file_set(EmuTapeFile *file, const char *path, const char *name, bool writable);

/* What was saved on the tape (`saved`: something since the last time), its whole file of
 * `size` bytes, written back to its file if it has one. False with why in `error`. */
bool emu_tape_file_flush(const EmuTapeFile *file, const uint8_t *bytes, size_t size, bool saved,
                         CoreError *error);

/* The tape's whole file of `size` bytes (a blank tape's: none) written at `path`, its file
 * from then on (written back to). False with why in `error`. */
bool emu_tape_file_save_as(EmuTapeFile *file, const char *path, const uint8_t *bytes,
                           size_t size, CoreError *error);

/* The file forgotten (no tape). */
void emu_tape_file_close(EmuTapeFile *file);

/* ---- Files and ZIP archives ------------------------------------------------- */

/* Whether the program opens a file of this name (a snapshot, a tape, a disk...). */
typedef bool (*EmuOpenableFn)(CoreStr name);
typedef void (*EmuFileFn)(void *user, const char *name);

/* The files of the ZIP archive at `path` the program opens (`openable`; not folders, nor
 * those some archivers add, "__MACOSX/"), each to `fn`. False with why in `error` when it
 * cannot be read or holds none. */
bool emu_archive_files(const char *path, EmuOpenableFn openable, EmuFileFn fn, void *user,
                       CoreError *error);

/* The bytes of the file at `path` (core_free them) or, when it is a ZIP archive (by its
 * content), of its file `entry` there (NULL: the first the program opens); its name (the
 * path, or the archive's name of it) appended to `name`, whether it came from an archive in
 * `archived`. */
bool emu_read_file(const char *path, const char *entry, EmuOpenableFn openable,
                   uint8_t **bytes, size_t *size, CoreStrBuf *name, bool *archived,
                   CoreError *error);

/* ---- Saves ------------------------------------------------------------------- */

/* Where a cartridge's battery RAM is kept (emu_save.c): config/PROGRAM/saves/NAME`extension`,
 * NAME the ROM's file name `base` without its extension. */
bool emu_save_path(const char *program, const char *base, const char *extension,
                   CoreStrBuf *out, CoreError *error);

/* `size` bytes written at `path` atomically, its folder made first. */
bool emu_save_write(const char *path, const uint8_t *bytes, size_t size, CoreError *error);

/* The save at `path` into `out`, which it must fill (`size` bytes): `found` whether there is
 * one; false with why (another size, unreadable). */
bool emu_save_read(const char *path, uint8_t *out, size_t size, bool *found, CoreError *error);

/* ---- Pictures ----------------------------------------------------------------- */

/* 0xRRGGBB pixels as a PNG file (core/png), written atomically. */
bool emu_write_png(const char *path, const uint32_t *pixels, int stride, int width, int height);

CORE_EXTERN_C_END

#endif /* EMU_FRONT_EMU_FRONT_H */
