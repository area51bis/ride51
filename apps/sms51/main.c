/*
 * apps/sms51/main.c - The Master System emulator, standalone (D-099, 17
 * §11 step 2).
 *
 * A Master System, with a cartridge or a card if one is given: in its
 * window, an application of the ui library with its menus (the screen,
 * pad 1 and the sound at real speed; window.cpp), or headless (what is in
 * on stdout at the end).
 *
 * Usage: sms51 [options] [FILE]
 *   sms51 --version prints its version.
 *   FILE is a ROM (.sms; .bin with a Master System's header), or a ZIP archive of
 *   one: a cartridge, or with --card a card.
 *   --machine ID        the model (default sms: the Master System, NTSC;
 *                       sms-pal, sms2, sms2-pal, sms-jp)
 *   --mapper none|sega|codemasters|korean  the cartridge's mapper
 *                       (default: guessed from the ROM, and the title says
 *                       so)
 *   --card              FILE is a card (the models with the card slot)
 *   --bios              boot through the model's BIOS (the user's: the first
 *                       file in config/sms51/roms that is one of its dumps,
 *                       by SHA-1); without it the machine starts the medium
 *                       itself
 *   --rom-dir DIR       where the BIOSes are (default config/sms51/roms)
 *   --phaser 1|2        the Light Phaser in controller port 1 or 2 (the
 *                       mouse aims, its left button the trigger)
 *   A cartridge's RAM is kept in config/sms51/saves (its ROM's name, .sav):
 *   read when it is inserted, written when it is taken out and at the end.
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   --entry ADDR        debugging: run to ADDR (hex), the program's first
 *                       instruction, before the debugger takes it; without
 *                       it the debugger finds the machine as it starts
 *   and the options of every emulator (emu_front.h): --headless, --timeout,
 *   --unlimited, --mute, --style, --screenshot, --screenshot-at,
 *   --debug-port, --debug-token, --screen.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason on stderr).
 */
#include "sms51/app/sms51.h"

#include "app/version.h"
#include "core/alloc.h"
#include "plat/process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Options (the common ones: emu_options) ------------------------------------ */

static bool opt_machine(void *o, const char *v)
{
    ((Options *)o)->model = sms_model_find(v);
    return ((Options *)o)->model != NULL;
}

static bool opt_mapper(void *o, const char *v)
{
    ((Options *)o)->mapper = sms_mapper_find(v);
    return ((Options *)o)->mapper != SMS_MAPPER_COUNT;
}

static bool opt_card(void *o, const char *v)
{
    (void)v;
    ((Options *)o)->card = true;
    return true;
}

static bool opt_bios(void *o, const char *v)
{
    (void)v;
    ((Options *)o)->bios = true;
    return true;
}

static bool opt_rom_dir(void *o, const char *v)
{
    ((Options *)o)->rom_dir = v;
    return true;
}

static bool opt_phaser(void *o, const char *v)
{
    ((Options *)o)->phaser = strcmp(v, "1") == 0 ? 0 : strcmp(v, "2") == 0 ? 1 : -2;
    return ((Options *)o)->phaser >= 0;
}

static bool opt_seconds(void *o, const char *v)
{
    ((Options *)o)->seconds = atof(v);
    return ((Options *)o)->seconds > 0;
}

static bool opt_entry(void *o, const char *v)
{
    return emu_parse_address(v, &((Options *)o)->entry);
}

static const EmuOption OPTIONS[] = {
    { "--machine", true, opt_machine }, { "--mapper", true, opt_mapper },
    { "--card", false, opt_card },      { "--seconds", true, opt_seconds },
    { "--bios", false, opt_bios },      { "--rom-dir", true, opt_rom_dir },
    { "--phaser", true, opt_phaser },   { "--entry", true, opt_entry },
};

static void usage(void)
{
    fputs("usage: sms51 --version\n"
          "       sms51 [--headless] [--machine sms|sms-pal|sms2|sms2-pal|sms-jp]\n"
          "             [--mapper none|sega|codemasters|korean] [--card]\n"
          "             [--bios] [--rom-dir DIR] [--phaser 1|2]\n"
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
    f.bios = o->bios;
    if (!front_make_machine(&f, o->model != NULL ? o->model : &sms_model_sms, &err)) {
        fprintf(stderr, "sms51: %s\n", err.message);
    } else if (o->file != NULL && !front_open(&f, o->card ? SMS_CARD : SMS_CARTRIDGE, o->file,
                                              NULL, o->mapper, &err)) {
        fprintf(stderr, "sms51: %s\n", err.message);
    } else {
        if (!o->common.headless && !o->common.mute) {
            f.audio = emu_audio_open(&f.m->sound, "sms51");
        }
        result = emu_run(&o->common, &RUNNER, &f);
        if (!front_flush_save(&f, &err)) {
            fprintf(stderr, "sms51: %s\n", err.message);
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
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_SMS51, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    o.mapper = SMS_MAPPER_GUESS;
    o.seconds = 10;
    o.phaser = -1;
    o.entry = -1;
    if (!parse(argc, argv, &o)) {
        usage();
        return EMU_EXIT_FAILED;
    }
    return run(&o);
}
