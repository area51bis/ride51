/*
 * apps/ride-msx/main.c - The MSX1 emulator, standalone (D-098, 16 §9 step 2).
 *
 * An MSX1, with a cartridge or a tape if one is given: in its window, an
 * application of the ui library with its menus (the screen, the keyboard
 * and the sound at real speed; window.cpp), or headless (the screen's
 * text on stdout at the end).
 *
 * Usage: ride-msx [options] [FILE]
 *   ride-msx --version prints its version.
 *   ride-msx --describe prints its settings as JSON (D-135, for the IDE).
 *   FILE is a cartridge's ROM (.rom, .mx1, .mx2), in cartridge slot 1, a
 *   tape (.cas, .tsx, .tzx), in the deck, or a ZIP archive of one.
 *   --machine ID        the model (default cbios: C-BIOS, 60 Hz;
 *                       cbios-eu at 50 Hz; cbios-br Brazilian; cbios-jp
 *                       Japanese; cbios-msx2, cbios-msx2-eu,
 *                       cbios-msx2-br, cbios-msx2-jp the same, MSX2s;
 *                       vg8020 the Philips VG 8020, nms8245 the
 *                       Philips NMS 8245 (an MSX2, its drive), svi728-es,
 *                       v20-fr, cf2700-de, cf2700-gb: their ROMs the
 *                       user's in config/ride-msx/roms)
 *   --mapper auto|plain|ascii8|ascii16|konami|ascii16x|konamiscc  the
 *                       cartridge's mapper (default auto: guessed from the
 *                       ROM, and the title says so)
 *   --rom-dir DIR       where the BIOS ROMs are (default: data/msx beside
 *                       the program for C-BIOS, config/ride-msx/roms for a
 *                       real machine's)
 *   --auto-load         a tape: its first program runs once the BIOS has
 *                       started (a binary at once; else CLOAD and RUN, or
 *                       RUN"CAS:", typed: MSX-BASIC's)
 *   --fast-load         a tape loads at once (the BIOS's TAPION and TAPIN),
 *                       and the machine runs at full speed while it turns
 *   --msx-music         MSX-MUSIC (C-BIOS's ROM and the YM2413) in cartridge
 *                       slot 2
 *   --joystick          the arrows move joystick 1, Left Alt and Right Alt
 *                       are its buttons A and B (else the keyboard's keys)
 *   --input TEXT        keys typed once the BIOS has started: characters as
 *                       the keys that give them (capitals and the symbols
 *                       above the keys with SHIFT, "\n" is RETURN)
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   --entry ADDR        debugging: run to ADDR (hex), the program's first
 *                       instruction, before the debugger takes it; without
 *                       it a cartridge's INIT, run from its slot, or the
 *                       machine as it starts
 *   and the options of every emulator (emu_front.h): --headless, --timeout,
 *   --unlimited, --mute, --style, --screenshot, --screenshot-at,
 *   --debug-port, --debug-token, --screen.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason on stderr, and in a message box in its window).
 */
#include "ride-msx/app/ride_msx.h"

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

static bool opt_auto_load(void *o, const char *v)
{
    (void)v;
    ((Options *)o)->auto_load = true;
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

/* the program's own; its settings (data/emulators/ride-msx.json) are read through common.ui */
static const EmuOption OPTIONS[] = {
    { "--rom-dir", true, opt_rom_dir },      { "--seconds", true, opt_seconds },
    { "--auto-load", false, opt_auto_load }, { "--entry", true, opt_entry },
};

static void usage(void)
{
    fputs("usage: ride-msx --version\n"
          "       ride-msx --describe\n"
          "       ride-msx [--headless] [--machine cbios|cbios-eu|cbios-br|cbios-jp|\n"
          "             cbios-msx2|cbios-msx2-eu|cbios-msx2-br|cbios-msx2-jp|vg8020|\n"
          "             nms8245|svi728-es|v20-fr|cf2700-de|cf2700-gb]\n"
          "             [--mapper auto|plain|ascii8|ascii16|konami|ascii16x|konamiscc]\n"
          "             [--rom-dir DIR]\n"
          "             [--auto-load] [--fast-load] [--joystick] [--msx-music]\n"
          "             [--input TEXT] [--seconds N] [--timeout N] [--unlimited] [--mute]\n"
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
    f.input = emu_input_unescape(o->common.input);
    f.tape_traps = front_setting(o, MSX_SET_FAST_LOAD) != 0;
    front_set_joystick(&f, front_setting(o, MSX_SET_JOYSTICK) != 0);
    if (!front_make_machine(&f, msx_model_find(front_setting_id(o, MSX_SET_MACHINE)), &err)) {
        emu_window_fail(&o->common, "ride-msx", err.message);
    } else if (front_setting(o, MSX_SET_MSX_MUSIC) != 0 && !front_msx_music(&f, true, &err)) {
        emu_window_fail(&o->common, "ride-msx", err.message);
    } else if (o->file != NULL &&
               !front_open(&f, o->file, NULL, front_mapper_of(front_setting_id(o, MSX_SET_MAPPER)),
                           o->auto_load, &err)) {
        emu_window_fail(&o->common, "ride-msx", err.message);
    } else {
        if (f.input[0] != '\0') {
            front_type_at_boot(&f, f.input);
        }
        if (!o->common.headless && !o->common.mute) {
            f.audio = emu_audio_open(&f.m->sound, "ride-msx");
        }
        result = emu_run(&o->common, &RUNNER, &f);
        if (!front_flush_disks(&f, &err) || !front_flush_tape(&f, &err) ||
            !front_save_clock(&f, &err)) {
            fprintf(stderr, "ride-msx: %s\n", err.message);
            result = EMU_EXIT_FAILED;
        }
    }
    emu_disk_files_close(&f.disks);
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
    if (app_version_requested(APP_PROGRAM_RIDE_MSX, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    if (!front_load_ui(&o.ui, &err)) {
        fprintf(stderr, "ride-msx: %s\n", err.message);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    if (emu_ui_describe_requested(&o.ui, "ride-msx", argc, argv)) {   /* for the IDE (D-135) */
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
