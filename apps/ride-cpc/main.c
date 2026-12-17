/*
 * apps/ride-cpc/main.c - The Amstrad CPC emulator, standalone (D-083, 15 §9
 * step 2).
 *
 * A CPC 464 or 6128, with a snapshot, a tape or a disk if one is given: in its
 * window, an application of the ui library with its menus (the screen,
 * the keyboard and the sound at real speed; window.cpp), or headless (the
 * screen's text on stdout at the end).
 *
 * Usage: ride-cpc [options] [FILE]
 *   ride-cpc --version prints its version.
 *   ride-cpc --describe prints its settings as JSON (D-135, for the IDE).
 *   FILE is a snapshot (.sna, versions 1-3), loaded as it was saved (in
 *   the model and CRTC type it is of), or a tape (.cdt, .tzx), put in the
 *   deck with PLAY down: it turns when the firmware starts the motor
 *   (RUN"; on the 6128 after |TAPE), at full speed in the window while
 *   it does. Or a disk (.dsk), in drive A (the 6128 made for it); its
 *   changes are written back to the file.
 *   --auto-load         with a tape: its first program runs; a binary file
 *                       at once, as RUN" would once loaded (BASIC's prompt
 *                       reached at full speed, the file put in memory, the
 *                       tape after it), another loaded as typed (RUN" and a
 *                       key; |TAPE first on the 6128); with a disk: its
 *                       program (DISC, the commercial disks' convention,
 *                       else its first), binary code at once, another by
 *                       RUN" typed
 *   --fast-load         each record the firmware reads from a tape goes to
 *                       memory at once, and a program loading runs at full
 *                       speed (by default tapes play as on the machine)
 *   --machine 464|6128  the model (default 6128)
 *   --crtc model|0-4    the CRTC's type (default model: the model's, 0 on the
 *                       464, 1 on the 6128; 15 §4)
 *   --rom-dir DIR       where the ROMs are (cpc464.rom, cpc6128.rom,
 *                       amsdos.rom; default: data/cpc beside the program)
 *   --input TEXT        keys typed when BASIC is ready: characters as the
 *                       keys that give them (capitals and the symbols above
 *                       the keys with SHIFT, "\n" is RETURN)
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   --csl FILE          headless: runs CSL script FILE (Longshot's Cpc Script
 *                       Language 1.5, csl.c: keys, waits, media, CRTC types,
 *                       screenshots, and those the program asks for with SSM
 *                       codes), then ends (its errors: exit status 125)
 *   --csl-screenshots DIR  where the script's screenshots go (default: its
 *                       screenshot_dir, else the script's folder)
 *   --entry ADDR        debugging: run to ADDR (hex), the program's first
 *                       instruction, before the debugger takes it; without
 *                       it the debugger finds the machine as it starts
 *   and the options of every emulator (emu_front.h): --headless,
 *   --timeout, --unlimited, --mute, --style, --debug-port, --debug-token,
 *   --screen, --screenshot, --screenshot-at.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason on stderr, and in a message box in its window).
 */
#include "ride-cpc/app/ride_cpc.h"

#include "app/version.h"
#include "core/alloc.h"
#include "emu/window/emu_window_fail.h"
#include "plat/process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Options (the common ones: emu_options) ------------------------------------ */

static bool opt_rom_dir(void *o, const char *v)
{
    ((Options *)o)->rom_dir = v;
    return true;
}

static bool opt_seconds(void *o, const char *v)
{
    ((Options *)o)->seconds = atof(v);
    return ((Options *)o)->seconds > 0;
}

static bool opt_auto_load(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->auto_load = true;
    return true;
}

static bool opt_csl(void *o, const char *v)
{
    ((Options *)o)->csl = v;
    return true;
}

static bool opt_csl_screenshots(void *o, const char *v)
{
    ((Options *)o)->csl_screenshots = v;
    return true;
}

static bool opt_entry(void *o, const char *v)
{
    return emu_parse_address(v, &((Options *)o)->entry);
}

/* the program's own; its settings (data/emulators/ride-cpc.json) are read through common.ui */
static const EmuOption OPTIONS[] = {
    { "--csl", true, opt_csl },         { "--csl-screenshots", true, opt_csl_screenshots },
    { "--auto-load", false, opt_auto_load }, { "--rom-dir", true, opt_rom_dir },
    { "--seconds", true, opt_seconds }, { "--entry", true, opt_entry },
};

static void usage(void)
{
    fputs("usage: ride-cpc --version\n"
          "       ride-cpc --describe\n"
          "       ride-cpc [--headless] [--machine 464|6128] [--crtc model|0-4]\n"
          "             [--rom-dir DIR] [--input TEXT] [--auto-load] [--fast-load]\n"
          "             [--seconds N] [--timeout N] [--unlimited] [--mute]\n"
          "             [--headless --csl FILE [--csl-screenshots DIR]]\n"
          "             [--style retro|modern]\n"
          "             [--debug-port N [--debug-token TEXT] [--entry ADDR]]\n"
          "             [--screenshot FILE [--screenshot-at SECONDS]]\n"
          "             [SNAPSHOT | TAPE | DISK]\n", stderr);
}

static bool parse(int argc, char **argv, Options *o)
{
    int i = emu_options_parse(argc, argv, &o->common, OPTIONS, CORE_ARRAY_COUNT(OPTIONS), o);
    if (i < 0 || i + 1 < argc) {
        return false;
    }
    o->file = i < argc ? argv[i] : NULL;
    if (o->csl != NULL && !o->common.headless) {
        fputs("ride-cpc: --csl runs headless\n", stderr);
        return false;
    }
    if (o->csl != NULL && o->common.debug_port >= 0) {
        fputs("ride-cpc: --csl does not debug\n", stderr);
        return false;
    }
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
    const CpcModel *model;
    int result = EMU_EXIT_FAILED;
    front_init(&f, o);
    model = front_apply_settings(&f);
    f.input = emu_input_unescape(o->common.input);
    if (!front_make_machine(&f, model, &err)) {
        emu_window_fail(&o->common, "ride-cpc", err.message);
    } else {
        if (o->file != NULL && !front_open(&f, o->file, NULL, o->auto_load, f.input, &err)) {
            emu_window_fail(&o->common, "ride-cpc", err.message);
        } else {
            if (o->file == NULL && f.input[0] != '\0') {
                front_type_at_boot(&f, f.input);
            }
            if (!o->common.headless && !o->common.mute) {
                f.audio = emu_audio_open(&f.m->sound, "ride-cpc");
            }
            if (o->csl != NULL) {
                result = csl_run(&f, o->csl, o->csl_screenshots, &err) ? 0 : EMU_EXIT_FAILED;
                if (result != 0) {
                    fprintf(stderr, "ride-cpc: %s\n", err.message);
                }
            } else {
                result = emu_run(&o->common, &RUNNER, &f);
            }
        }
        if (!front_flush_disks(&f, &err)) {
            fprintf(stderr, "ride-cpc: %s\n", err.message);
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
    if (app_version_requested(APP_PROGRAM_RIDE_CPC, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    if (!front_load_ui(&o.ui, &err)) {
        fprintf(stderr, "ride-cpc: %s\n", err.message);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    if (emu_ui_describe_requested(&o.ui, "ride-cpc", argc, argv)) {   /* for the IDE (D-135) */
        emu_ui_fini(&o.ui);
        return 0;
    }
    o.common.ui = &o.ui;
    o.entry = -1;
    o.seconds = 10;
    if (parse(argc, argv, &o)) {
        result = run(&o);
    } else {
        usage();
        result = EMU_EXIT_FAILED;
    }
    emu_ui_fini(&o.ui);
    return result;
}
