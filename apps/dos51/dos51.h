/*
 * apps/dos51/dos51.h - Internals shared by the files of the PC emulator.
 *
 * The emulator is the machine and its running (C99: main.c, run.c; the
 * pacing, audio and pictures of emu/front) and, unless it runs headless,
 * an application of the ui library (C++98: window.cpp, D-051): its
 * window, menus and the screen.
 */
#ifndef APPS_DOS51_DOS51_H
#define APPS_DOS51_DOS51_H

#include "core/str.h"
#include "emu/dos/dos.h"
#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/pc/pc_debug.h"
#include "plat/net.h"
#include "rdp/rdp_server.h"

CORE_EXTERN_C_BEGIN

typedef struct Options {
    EmuOptions  common;         /* --headless, --debug-port, ... (emu_front.h) */
    DosConfig   dos;
    X86Model    cpu;
    PcVideoAdapter video;
    PcSoundCard sound;
    unsigned    mhz, ram_kb;
    double      max_seconds;
    const char *open;           /* --open: a program of the host run from the shell */
    CoreStrBuf  arguments;
    CoreStrBuf  config_sys;     /* config/dos51/CONFIG.SYS (DosConfig's) */
    CoreStrBuf  autoexec_bat;
    char        program83[13];  /* PROGRAM's host file by its DOS name (host_program) */
} Options;

/* The game port's joysticks (Options ▸ Input..., config/dos51/input.json): A and B, each up,
 * down, left, right, button 1 and button 2. By default the first gamepad joystick A (its
 * D-pad and left stick, A button 1, B button 2), the second B, no key (the PC's keyboard
 * has them); a joystick is connected while a gamepad it has is, or it has a key. */
enum { DOS_JOYSTICK_A, DOS_JOYSTICK_B, DOS_CONTROLLER_COUNT };
extern const EmuController DOS_CONTROLLERS[DOS_CONTROLLER_COUNT];

/* The running emulator. */
typedef struct Front {
    const Options *o;
    PcMachine     *m;
    Bios          *bios;
    Dos           *dos;
    EmuAudio      *audio;       /* NULL headless, muted, or without a device */
    RdpServer     *server;      /* NULL unless debugging */
    PcDebug       *debug;
    bool           started;     /* the program reached its first instruction */
    char           name[80];
    uint16_t       image;
    char          *input;       /* --input with "\n" as Enter ... */
    const char    *next;        /* ... and what is left to type */
    uint64_t       wait_until;  /* "\w" in it: typing goes on at this time (0: not waiting) */
    int            picture_w, picture_h;   /* the picture shown ... */
    uint64_t       picture_key;            /* ... and its key (0: draw it again) */
    int            rest_x, rest_y;         /* mouse movement short of a count */
    unsigned       buttons;
    EmuInput      *controllers; /* the joysticks (D-112) */
} Front;

/* ---- run.c ----------------------------------------------------------------- */

/* The joysticks: their mappings read (front_joysticks_fini at the end), and into the
 * machine's game port. */
void front_joysticks_init(Front *front);
void front_joysticks_fini(Front *front);

/* Types `text` after what is still to be typed ("\r" is Enter). */
void front_type(Front *front, const char *text);

/* Where a host directory would be mounted by default: C:\NAME, its 8.3
 * name made unique among the mounts (NAME, then NAME2, ...). */
void front_mount_point(const Front *front, const char *host_dir, char out[DOS_WHERE_MAX]);

/* Runs a program of the host from the shell: its directory mounted at
 * C:\NAME (or where it is mounted already), then "C:", "CD \NAME" and its
 * 8.3 name run by the shell unseen (dos_shell_queue). False with why in
 * `error`. */
bool front_open(Front *front, const char *host_path, CoreError *error);

/* The reset button: the machine is switched off and on (RAM cleared,
 * every device reset), the DOS boots again from INT 19h and runs its
 * program, or the shell; the mounts stay. What was still to be typed is
 * dropped. */
void front_reset(Front *front);

/* Runs the machine up to `target`, typing --input. True while the program
 * goes on; false when it ended or the machine stopped, with the exit
 * status in *result (why on stderr). */
bool front_run(Front *front, EmuTime target, int *result);

/* ---- The screen's keyboard and mouse, and its picture (the window's and the IDE's) ---- */

/* A host key by position (plat's scancode) to the PC's keyboard; a held key's repeat is
 * another press (the PC's typematic). */
void front_key(Front *front, unsigned scancode, bool down);
/* Host pointer movement over the picture shown width x height as mouse counts: 640 across
 * it, two per line of the driver's virtual screen down it (text: 8 lines a row). */
void front_mouse_motion(Front *front, int dx, int dy, int width, int height);
void front_mouse_buttons(Front *front, unsigned buttons);
/* The IDE's keys and mouse (RdpInputFn). */
void front_input(void *front, const RdpInput *input);
/* Whether the adapter's picture changed since it was last drawn (pc_video_picture_key, or its
 * size): its size then, and it counts as drawn. */
bool front_picture_due(Front *front, int *width, int *height);

/* Runs the program headless to its end, within the limits; the exit status. */
int run_headless(Front *front);

/* Debugging (D-050): listens, says "dos51: debug port N" on stderr and
 * boots to the program's first instruction, where the debugger finds it.
 * False (why on stderr) if it cannot. */
bool debug_start(Front *front);
/* Ends debugging; the exit status. */
int  debug_end(Front *front);
/* Serves the debugger with the picture in the IDE's screen (--screen); false (why on stderr)
 * if it is not one. */
bool run_integrated(Front *front);

/* The adapter's picture at its own size as a PNG image (headless). */
bool save_picture(PcMachine *machine, const char *path);

/* ---- window.cpp ------------------------------------------------------------ */

/* Runs the program (or serves the debugger) in the emulator's window, an
 * application of the ui library; the exit status. */
int window_run(Front *front);

CORE_EXTERN_C_END

#endif /* APPS_DOS51_DOS51_H */
