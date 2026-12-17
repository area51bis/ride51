/*
 * apps/ride-md/main.c - The Mega Drive emulator, standalone (D-149, 21 §10
 * step 3).
 *
 * A Mega Drive, with a cartridge if one is given: in its window, an
 * application of the ui library with its menus (the screen at real speed;
 * window.cpp), or headless (what is in on stdout at the end).
 *
 * Usage: ride-md [options] [FILE]
 *   ride-md --version prints its version.
 *   ride-md --describe prints its settings as JSON (D-135, for the IDE).
 *   FILE is a cartridge (.md, .bin, .gen, .smd), or a ZIP archive of one.
 *   --machine ID        the model (default genesis: NTSC; pal; japan)
 *   --tmss              the console has the TMSS (with its ROM when the ROMs'
 *                       folder has it: the user's dump, any name)
 *   --rom-dir DIR       where the TMSS's ROM is (default config/ride-md/roms)
 *   --pad1, --pad2 none|three|six   what is in control port 1 or 2 (default
 *                       three: a three-button pad)
 *   A cartridge's battery SRAM is kept in config/ride-md/saves (its ROM's
 *   name, .srm): read when it is inserted, written when it is taken out
 *   and at the end.
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   --entry ADDR        debugging: run to ADDR (hex, 24 bits), the program's
 *                       first instruction, before the debugger takes it;
 *                       without it the debugger finds the machine as it starts
 *   and the options of every emulator (emu_front.h): --headless, --timeout,
 *   --unlimited, --mute, --style, --screenshot, --screenshot-at,
 *   --debug-port, --debug-token, --screen.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason on stderr, and in a message box in its window).
 */
#include "ride-md/app/ride_md.h"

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

/* the program's own; its settings (data/emulators/ride-md.json) are read through common.ui */
static bool opt_entry(void *o, const char *v)
{
    return emu_parse_address_to(v, 0xFFFFFF, &((Options *)o)->entry);
}

static bool opt_rom_dir(void *o, const char *v)
{
    ((Options *)o)->rom_dir = v;
    return true;
}

static const EmuOption OPTIONS[] = {
    { "--seconds", true, opt_seconds },
    { "--rom-dir", true, opt_rom_dir },
    { "--entry", true, opt_entry },
};

static void usage(void)
{
    fputs("usage: ride-md --version\n"
          "       ride-md --describe\n"
          "       ride-md [--headless] [--machine genesis|pal|japan] [--tmss]\n"
          "             [--rom-dir DIR]\n"
          "             [--pad1 none|three|six] [--pad2 none|three|six]\n"
          "             [--seconds N] [--timeout N] [--unlimited] [--mute]\n"
          "             [--style retro|modern]\n"
          "             [--screenshot FILE [--screenshot-at SECONDS]]\n"
          "             [--debug-port N [--debug-token TEXT] [--entry ADDR]]\n"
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
    front_make_machine(&f, md_model_find(front_setting_id(o, MD_SET_MACHINE)));
    if (o->file != NULL && !front_open(&f, o->file, NULL, &err)) {
        emu_window_fail(&o->common, "ride-md", err.message);
    } else {
        if (!o->common.headless && !o->common.mute) {
            f.audio = emu_audio_open(&f.m->sound, "ride-md");
        }
        result = emu_run(&o->common, &RUNNER, &f);
        if (!front_flush_save(&f, &err)) {
            fprintf(stderr, "ride-md: %s\n", err.message);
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
    if (app_version_requested(APP_PROGRAM_RIDE_MD, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    if (!front_load_ui(&o.ui, &err)) {
        fprintf(stderr, "ride-md: %s\n", err.message);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    if (emu_ui_describe_requested(&o.ui, "ride-md", argc, argv)) {   /* for the IDE (D-135) */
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
