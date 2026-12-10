/*
 * emu/front/emu_front.h - What an emulator program's front end shares
 * (dos51, zx51; 07 §3, 02 §7): emulated time paced by the host's clock,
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
 * the program's own (`own`, set on `own_options`) or a common one. Returns
 * the index of that argument (argc if none), or -1 on an unknown option or
 * a wrong or missing value. */
int emu_options_parse(int argc, char **argv, EmuOptions *common, const EmuOption *own,
                      size_t own_count, void *own_options);

/* --input's text with "\n" as '\r' (Enter); core_free it. */
char *emu_input_unescape(const char *text);

/* A Z80 address in hex ("8000", "8000h"; --entry) into `address`; false if `text` is not one. */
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

/* ---- Pictures ----------------------------------------------------------------- */

/* 0xRRGGBB pixels as a PNG file (core/png), written atomically. */
bool emu_write_png(const char *path, const uint32_t *pixels, int stride, int width, int height);

CORE_EXTERN_C_END

#endif /* EMU_FRONT_EMU_FRONT_H */
