/*
 * apps/cpc51/main.c - The Amstrad CPC emulator, standalone (D-083, 15 §9
 * step 2).
 *
 * A CPC 464 or 6128, with a snapshot, a tape or a disk if one is given: in its
 * window, an application of the ui library with its menus (the screen,
 * the keyboard and the sound at real speed; window.cpp), or headless (the
 * screen's text on stdout at the end).
 *
 * Usage: cpc51 [options] [FILE]
 *   cpc51 --version prints its version.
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
 *   --crtc 0-4          the CRTC's type (default: the model's, 0 on the 464,
 *                       1 on the 6128; 15 §4)
 *   --green             the green monitor (GT65) instead of the color one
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
 * when it cannot run (the reason on stderr).
 */
#include "cpc51/app/cpc51.h"

#include "app/version.h"
#include "core/alloc.h"
#include "plat/process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Options (the common ones: emu_options) ------------------------------------ */

static bool opt_machine(void *o, const char *v)
{
    ((Options *)o)->model = cpc_model_find(v);
    return ((Options *)o)->model != NULL;
}

static bool opt_crtc(void *o, const char *v)
{
    char *end;
    long type = strtol(v, &end, 10);
    ((Options *)o)->crtc = (int)type;
    return *v != '\0' && *end == '\0' && type >= 0 && type < CPC_CRTC_TYPES;
}

static bool opt_green(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->green = true;
    return true;
}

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

static bool opt_fast_load(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->fast_load = true;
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
    char *end;
    long entry = strtol(v, &end, 16);
    ((Options *)o)->entry = entry;
    return *v != '\0' && *end == '\0' && entry >= 0 && entry <= 0xFFFF;
}

static const EmuOption OPTIONS[] = {
    { "--csl", true, opt_csl },         { "--csl-screenshots", true, opt_csl_screenshots },
    { "--auto-load", false, opt_auto_load }, { "--fast-load", false, opt_fast_load },
    { "--machine", true, opt_machine }, { "--crtc", true, opt_crtc },
    { "--green", false, opt_green },    { "--rom-dir", true, opt_rom_dir },
    { "--seconds", true, opt_seconds }, { "--entry", true, opt_entry },
};

static void usage(void)
{
    fputs("usage: cpc51 --version\n"
          "       cpc51 [--headless] [--machine 464|6128] [--crtc 0-4] [--green]\n"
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
        fputs("cpc51: --csl runs headless\n", stderr);
        return false;
    }
    if (o->csl != NULL && o->common.debug_port >= 0) {
        fputs("cpc51: --csl does not debug\n", stderr);
        return false;
    }
    return true;
}

/* ---- Running ------------------------------------------------------------------ */

/* Runs the machine, or serves it to the debugger, headless or in the
 * window; the exit status. */
static int run_front(Front *f)
{
    const EmuOptions *c = &f->o->common;
    int result;
    if (c->debug_port < 0) {
        return c->headless ? run_headless(f) : window_run(f);
    }
    if (!debug_start(f)) {
        debug_end(f);
        return EMU_EXIT_FAILED;
    }
    if (c->screen != NULL) {
        result = run_integrated(f) ? 0 : EMU_EXIT_FAILED;
    } else if (c->headless) {
        while (rdp_server_serve(f->server, 50)) {
        }
        result = 0;
    } else {
        result = window_run(f);
    }
    debug_end(f);
    return result;
}

static int run(const Options *o)
{
    Front f;
    CoreError err;
    const CpcModel *model = o->model != NULL ? o->model : &cpc_model_6128;
    int result = EMU_EXIT_FAILED;
    memset(&f, 0, sizeof f);
    f.o = o;
    f.crtc = o->crtc >= 0 ? (unsigned)o->crtc : model->crtc_type;
    f.green = o->green;
    f.tape_traps = o->fast_load;
    f.input = emu_input_unescape(o->common.input);
    if (!front_make_machine(&f, model, &err)) {
        fprintf(stderr, "cpc51: %s\n", err.message);
    } else {
        if (o->file != NULL && !front_open(&f, o->file, NULL, o->auto_load, f.input, &err)) {
            fprintf(stderr, "cpc51: %s\n", err.message);
        } else {
            if (o->file == NULL && f.input[0] != '\0') {
                front_type_at_boot(&f, f.input);
            }
            if (!o->common.headless && !o->common.mute) {
                f.audio = emu_audio_open(&f.m->sound, "cpc51");
            }
            if (o->csl != NULL) {
                result = csl_run(&f, o->csl, o->csl_screenshots, &err) ? 0 : EMU_EXIT_FAILED;
                if (result != 0) {
                    fprintf(stderr, "cpc51: %s\n", err.message);
                }
            } else {
                result = run_front(&f);
            }
        }
        if (!front_flush_disks(&f, &err)) {
            fprintf(stderr, "cpc51: %s\n", err.message);
            result = EMU_EXIT_FAILED;
        }
    }
    fflush(stdout);
    emu_audio_close(f.audio);
    cpc_machine_destroy(f.m);
    front_close_disks(&f);
    core_free(f.input);
    return result;
}

int main(int argc, char **argv)
{
    Options o;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_CPC51, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    o.crtc = -1;
    o.entry = -1;
    o.seconds = 10;
    if (!parse(argc, argv, &o)) {
        usage();
        return EMU_EXIT_FAILED;
    }
    return run(&o);
}
