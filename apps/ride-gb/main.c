/*
 * apps/ride-gb/main.c - The Game Boy emulator, standalone (D-147, 23 §10
 * step 3).
 *
 * A Game Boy, with a cartridge if one is given: in its window, an
 * application of the ui library with its menus (the screen and the pad at
 * real speed; window.cpp), or headless (what is in on stdout at the end).
 *
 * Usage: ride-gb [options] [FILE]
 *   ride-gb --version prints its version.
 *   ride-gb --describe prints its settings as JSON (D-135, for the IDE).
 *   FILE is a cartridge (.gb, .gbc), or a ZIP archive of one.
 *   --machine ID        the model (default dmg: the Game Boy; mgb: the Game
 *                       Boy Pocket; cgb: the Game Boy Color)
 *   --rom-dir DIR       where the boot ROMs are (default config/ride-gb/roms;
 *                       any name: known by their SHA-1, MAME's dumps): the
 *                       model's, when there, runs first
 *   A cartridge's battery RAM (and its clock) is kept in
 *   config/ride-gb/saves (its ROM's name, .sav): read when it is inserted,
 *   written when it is taken out and at the end.
 *   --entry ADDR        debugging: run to ADDR (hex), the program's first
 *                       instruction, once the boot ROM is gone, before the
 *                       debugger takes it; without it the debugger finds the
 *                       machine as it is switched on
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   and the options of every emulator (emu_front.h): --headless, --timeout,
 *   --unlimited, --mute, --style, --screenshot, --screenshot-at,
 *   --debug-port, --debug-token, --screen.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason on stderr, and in a message box in its window).
 */
#include "ride-gb/app/ride_gb.h"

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

/* the program's own; its settings (data/emulators/ride-gb.json) are read through common.ui */
static const EmuOption OPTIONS[] = {
    { "--entry", true, opt_entry },
    { "--rom-dir", true, opt_rom_dir },
    { "--seconds", true, opt_seconds },
};

static void usage(void)
{
    fputs("usage: ride-gb --version\n"
          "       ride-gb --describe\n"
          "       ride-gb [--headless] [--machine dmg|mgb|cgb] [--rom-dir DIR]\n"
          "             [--seconds N] [--timeout N] [--unlimited] [--mute]\n"
          "             [--style retro|modern]\n"
          "             [--debug-port N [--debug-token TEXT] [--entry ADDR]]\n"
          "             [--screenshot FILE [--screenshot-at SECONDS]]\n"
          "             [FILE]\n", stderr);
}

static bool parse(int argc, char **argv, Options *o)
{
    int i = emu_options_parse(argc, argv, &o->common, OPTIONS, CORE_ARRAY_COUNT(OPTIONS), o);
    if (i < 0 || i + 1 < argc) {
        return false;
    }
    o->file = i < argc ? argv[i] : NULL;
    return true;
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
    int result = EMU_EXIT_FAILED;
    front_init(&f, o);
    front_make_machine(&f, gb_model_find(front_setting_id(o, GB_SET_MACHINE)));
    if (o->file != NULL && !front_open(&f, o->file, NULL, &err)) {
        emu_window_fail(&o->common, "ride-gb", err.message);
    } else {
        if (!o->common.headless && !o->common.mute) {
            f.audio = emu_audio_open(&f.m->sound, "ride-gb");
        }
        result = emu_run(&o->common, &RUNNER, &f);
        if (!front_flush_save(&f, &err)) {
            fprintf(stderr, "ride-gb: %s\n", err.message);
            result = EMU_EXIT_FAILED;
        }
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
    int result;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_RIDE_GB, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    if (!front_load_ui(&o.ui, &err)) {
        fprintf(stderr, "ride-gb: %s\n", err.message);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    if (emu_ui_describe_requested(&o.ui, "ride-gb", argc, argv)) {   /* for the IDE (D-135) */
        emu_ui_fini(&o.ui);
        return 0;
    }
    o.common.ui = &o.ui;
    o.seconds = 10;
    o.entry = -1;
    if (parse(argc, argv, &o)) {
        result = run(&o);
    } else {
        usage();
        result = EMU_EXIT_FAILED;
    }
    emu_ui_fini(&o.ui);
    return result;
}
