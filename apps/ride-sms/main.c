/*
 * apps/ride-sms/main.c - The Master System, Game Gear, SG-1000, SC-3000 and
 * ColecoVision emulator, standalone (D-099, D-115, D-122, D-127, 17 §11
 * step 2).
 *
 * One of Sega's 8-bit machines, with a cartridge or a card if one is given: in its
 * window, an application of the ui library with its menus (the screen,
 * pad 1 and the sound at real speed; window.cpp), or headless (what is in
 * on stdout at the end).
 *
 * Usage: ride-sms [options] [FILE]
 *   ride-sms --version prints its version.
 *   ride-sms --describe prints its settings as JSON (D-135, for the IDE).
 *   FILE is a ROM (.sms, .gg, .sg, .sc, .col; .bin with a Master System's or Game
 *   Gear's header), or a ZIP archive of one: a cartridge, or with --card a
 *   card; or an SC-3000's tape (.bit, .tzx), into its deck (the machine an
 *   SC-3000), stopped: Tape > Play plays it. A cartridge for other machines
 *   makes the machine one of them (a Game Gear's a Game Gear of the region
 *   --machine has; a .sg an SG-1000 unless it is an SC-3000, a .sc an
 *   SC-3000, a .col a ColecoVision); a Master System's on a Game Gear runs
 *   it in its Master System mode.
 *   --machine ID        the model (default sms2: the Master System II,
 *                       NTSC; sms, sms-pal, sms2-pal, sms-jp, gg, gg-jp, sg1000,
 *                       sc3000, sc3000-pal, coleco, coleco-pal)
 *   --mapper ID         the cartridge's mapper: auto (the default: guessed
 *                       from the ROM, and the title says so), none, sega,
 *                       codemasters, korean; castle, othello, basic, music,
 *                       dahjee-a, dahjee-b (the SG-1000's and SC-3000's RAM);
 *                       megacart (the ColecoVision's)
 *   --card              FILE is a card (the models with the card slot)
 *   --bios              boot through the model's BIOS (the user's: the first
 *                       file in config/ride-sms/roms that is one of its dumps,
 *                       by SHA-1); without it the machine starts the medium
 *                       itself. A ColecoVision always looks for its BIOS;
 *                       without one it boots the cartridge itself (enough
 *                       for programs that do not call the BIOS)
 *   --rom-dir DIR       where the BIOSes are (default config/ride-sms/roms)
 *   --phaser none|1|2   the Light Phaser in controller port 1 or 2 (the
 *                       mouse aims, its left button the trigger; not on a
 *                       Game Gear)
 *   --joystick          an SC-3000's pads on the host's keys too (the
 *                       arrows, Z and X pad 1), before its keyboard
 *   --sgm               a ColecoVision's Super Game Module plugged in
 *   A cartridge's RAM is kept in config/ride-sms/saves (its ROM's name, .sav):
 *   read when it is inserted, written when it is taken out and at the end.
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   --entry ADDR        debugging: run to ADDR (hex), the program's first
 *                       instruction, before the debugger takes it; without
 *                       it the debugger finds the machine as it starts
 *   and the options of every emulator (emu_front.h): --headless, --timeout,
 *   --unlimited, --mute, --style, --screenshot, --screenshot-at,
 *   --debug-port, --debug-token, --screen.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason on stderr, and in a message box in its window).
 */
#include "ride-sms/app/ride_sms.h"

#include "app/version.h"
#include "core/alloc.h"
#include "emu/window/emu_window_fail.h"
#include "plat/process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Options (the common ones: emu_options) ------------------------------------ */

static bool opt_card(void *o, const char *v)
{
    (void)v;
    ((Options *)o)->card = true;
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

static bool opt_entry(void *o, const char *v)
{
    return emu_parse_address(v, &((Options *)o)->entry);
}

/* the program's own; its settings (data/emulators/ride-sms.json) are read through common.ui */
static const EmuOption OPTIONS[] = {
    { "--card", false, opt_card },       { "--seconds", true, opt_seconds },
    { "--rom-dir", true, opt_rom_dir },  { "--entry", true, opt_entry },
};

static void usage(void)
{
    fputs("usage: ride-sms --version\n"
          "       ride-sms --describe\n"
          "       ride-sms [--headless] [--machine ID] [--mapper ID] [--card]\n"
          "             [--bios] [--rom-dir DIR] [--phaser none|1|2] [--joystick] [--sgm]\n"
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
    if (!front_make_machine(&f, sms_model_find(front_setting_id(o, SMS_SET_MACHINE)),
                            &err)) {
        emu_window_fail(&o->common, "ride-sms", err.message);
    } else if (o->file != NULL && !front_open(&f, o->card ? SMS_CARD : SMS_CARTRIDGE, o->file,
                                              NULL,
                                              front_mapper_of(front_setting_id(o, SMS_SET_MAPPER)),
                                              &err)) {
        emu_window_fail(&o->common, "ride-sms", err.message);
    } else {
        if (!o->common.headless && !o->common.mute) {
            f.audio = emu_audio_open(&f.m->sound, "ride-sms");
        }
        result = emu_run(&o->common, &RUNNER, &f);
        if (!front_flush_save(&f, &err) || !front_flush_tape(&f, &err)) {
            fprintf(stderr, "ride-sms: %s\n", err.message);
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
    if (app_version_requested(APP_PROGRAM_RIDE_SMS, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    if (!front_load_ui(&o.ui, &err)) {
        fprintf(stderr, "ride-sms: %s\n", err.message);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    if (emu_ui_describe_requested(&o.ui, "ride-sms", argc, argv)) {   /* for the IDE (D-135) */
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
