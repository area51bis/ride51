/*
 * apps/ride-atari/main.c - The Atari 8-bit emulator, standalone (D-148, 22).
 *
 * An Atari 800XL, 130XE, 65XE, XE Game System, 800 or 400: in its window,
 * an application of the ui library with its menus (the screen, the
 * keyboard, the console's keys, the joysticks and paddles at real speed;
 * window.cpp), or headless (the text screen on stdout at the end).
 *
 * Usage: ride-atari [options] [FILE]
 *   ride-atari --version prints its version.
 *   FILE is a program (.xex, .com, .obx) or a disk (.atr), or a ZIP archive of
 *   one: the machine started without BASIC, the program loaded as the OS
 *   boots, the disk in D1 booted.
 *   ride-atari --describe prints its settings as JSON (D-135, for the IDE).
 *   --machine ID        the model (default 800xl; 130xe, 65xe, xegs, 800, 400)
 *   --video ID          the video standard (default pal; ntsc)
 *   --basic             the XL/XE's BASIC on (default; --no-basic: off, Option
 *                       held as the machine starts)
 *   --fast-load         the OS's SIO calls for the drives done at once
 *                       (--no-fast-load, the default: on the serial bus)
 *   --port1 ID          what port 1 has (default joystick; paddles), --port2
 *                       port 2's
 *   --rom-dir DIR       where Atari's firmware is (default config/ride-atari/roms;
 *                       the OS, BASIC, the XEGS's game, any name: known by
 *                       their SHA-1); without it Altirra's, from data/atari
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   --entry ADDR        debugging: run to ADDR (hex), the program's first
 *                       instruction, once it is loaded and run, before the
 *                       debugger takes it; without it the debugger finds the
 *                       machine at the reset vector
 *   and the options of every emulator (emu_front.h): --headless, --timeout,
 *   --unlimited, --mute, --style, --screenshot, --screenshot-at,
 *   --debug-port, --debug-token, --screen.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason on stderr and in a message box in its window).
 */
#include "ride-atari/app/ride_atari.h"

#include "app/version.h"
#include "emu/window/emu_window_fail.h"
#include "plat/process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Options (the common ones: emu_options) ------------------------------------ */

static bool opt_seconds(void *o, const char *v)
{
    ((Options *)o)->seconds = atof(v);
    return ((Options *)o)->seconds > 0;
}

static bool opt_rom_dir(void *o, const char *v)
{
    ((Options *)o)->rom_dir = v;
    return true;
}

static bool opt_entry(void *o, const char *v)
{
    return emu_parse_address(v, &((Options *)o)->entry);
}

/* the program's own; its settings (data/emulators/ride-atari.json) are read through
 * common.ui */
static const EmuOption OPTIONS[] = {
    { "--entry", true, opt_entry },
    { "--rom-dir", true, opt_rom_dir },
    { "--seconds", true, opt_seconds },
};

static void usage(void)
{
    fputs("usage: ride-atari --version\n"
          "       ride-atari --describe\n"
          "       ride-atari [--headless] [--machine 800xl|130xe|65xe|xegs|800|400]\n"
          "             [--video pal|ntsc] [--basic] [--fast-load] [--rom-dir DIR]\n"
          "             [--port1 joystick|paddles] [--port2 joystick|paddles]\n"
          "             [--seconds N] [--timeout N] [--unlimited] [--style retro|modern]\n"
          "             [--debug-port N [--debug-token TEXT] [--entry ADDR]]\n"
          "             [--screenshot FILE [--screenshot-at SECONDS]] [FILE]\n", stderr);
}

/* ---- Running ------------------------------------------------------------------ */

/* The front's ways of running, for emu_run. */
static int headless(void *f)
{
    return run_headless((Front *)f);
}

static int window(void *f)
{
    return window_run((Front *)f);
}

static bool integrated(void *f)
{
    return run_integrated((Front *)f);
}

static RdpServer *debugging(void *f)
{
    return debug_start((Front *)f) ? ((Front *)f)->server : NULL;
}

static void debugged(void *f)
{
    debug_end((Front *)f);
}

static const EmuRunner RUNNER = { headless, window, integrated, debugging, debugged };

static int run(const Options *o)
{
    Front f;
    CoreError err;
    int result;
    front_init(&f, o);
    if (!front_make_machine(&f, atari_model_find(front_setting_id(o, ATARI_SET_MACHINE)),
                            strcmp(front_setting_id(o, ATARI_SET_VIDEO), "pal") == 0, &err)) {
        front_fini(&f);
        return emu_window_fail(&o->common, "ride-atari", err.message);
    }
    if (o->file != NULL && !front_open(&f, o->file, NULL, &err)) {
        result = emu_window_fail(&o->common, "ride-atari", err.message);
        front_fini(&f);
        return result;
    }
    if (!o->common.headless && !o->common.mute) {
        f.audio = emu_audio_open(&f.m->sound, "ride-atari");
    }
    result = emu_run(&o->common, &RUNNER, &f);
    if (!front_flush_media(&f, &err)) {                 /* what was written goes back */
        fprintf(stderr, "ride-atari: %s\n", err.message);
        result = EMU_EXIT_FAILED;
    }
    fflush(stdout);
    emu_audio_close(f.audio);
    front_fini(&f);
    return result;
}

int main(int argc, char **argv)
{
    Options o;
    CoreError err;
    int result, i;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_RIDE_ATARI, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    if (!front_load_ui(&o.ui, &err)) {
        fprintf(stderr, "ride-atari: %s\n", err.message);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    if (emu_ui_describe_requested(&o.ui, "ride-atari", argc, argv)) {   /* for the IDE */
        emu_ui_fini(&o.ui);
        return 0;
    }
    o.common.ui = &o.ui;
    o.seconds = 10;
    o.entry = -1;
    i = emu_options_parse(argc, argv, &o.common, OPTIONS, CORE_ARRAY_COUNT(OPTIONS), &o);
    if (i >= 0 && i + 1 >= argc) {
        o.file = i < argc ? argv[i] : NULL;
        result = run(&o);
    } else {
        usage();
        result = EMU_EXIT_FAILED;
    }
    emu_ui_fini(&o.ui);
    return result;
}
