/*
 * apps/ride-c64/main.c - The C64 emulator, standalone (D-137, 19 §11 step 1).
 *
 * A Commodore 64, with a program if one is given: in its window, an
 * application of the ui library with its menus (the screen, the keyboard
 * and the joysticks at real speed; window.cpp), or headless (the text
 * screen on stdout at the end).
 *
 * Usage: ride-c64 [options] [FILE]
 *   ride-c64 --version prints its version.
 *   ride-c64 --describe prints its settings as JSON (D-135, for the IDE).
 *   FILE is a program (.prg), a tape archive (.t64: its first file), a
 *   tape (.tap), a disk (.d64) or a cartridge (.crt), or a ZIP archive of
 *   one: a program loaded
 *   once the KERNAL waits for a key, RUN typed if it is BASIC's; a tape in
 *   the datasette, PLAY pressed and Shift+RUN/STOP typed then (LOAD and
 *   RUN); a disk in the 1541, LOAD"*",8,1 and RUN typed; a cartridge in the
 *   expansion port.
 *   --machine ID        the model (default pal: the C64, PAL; ntsc, c64c)
 *   --drive ID          the disk drive, device 8 (default 1541; 1541-ii, none)
 *   --fast-load         a tape's KERNAL blocks read and saved at once, a disk's LOAD at
 *                       once, the rest at full speed (--no-fast-load: as on the machine)
 *   --rom-dir DIR       where the firmware is (default config/ride-c64/roms;
 *                       BASIC, the KERNAL and the characters' ROM, any
 *                       name: known by their SHA-1, MAME's dumps; the
 *                       drive's DOS, 16 KB, if there: else no drive)
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   --entry ADDR        debugging: run to ADDR (hex), the program's first
 *                       instruction, once it is loaded and run, before the
 *                       debugger takes it; without it the debugger finds the
 *                       machine at the reset vector
 *   and the options of every emulator (emu_front.h): --headless, --timeout,
 *   --unlimited, --mute, --style, --screenshot, --screenshot-at,
 *   --debug-port, --debug-token, --screen.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason, a ROM missing, on stderr and in a message box in its window).
 */
#include "ride-c64/app/ride_c64.h"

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

/* the program's own; its settings (data/emulators/ride-c64.json) are read through common.ui */
static const EmuOption OPTIONS[] = {
    { "--entry", true, opt_entry },
    { "--rom-dir", true, opt_rom_dir },
    { "--seconds", true, opt_seconds },
};

static void usage(void)
{
    fputs("usage: ride-c64 --version\n"
          "       ride-c64 --describe\n"
          "       ride-c64 [--headless] [--machine pal|ntsc|c64c]\n"
          "             [--drive 1541|1541-ii|none] [--fast-load]\n"
          "             [--rom-dir DIR] [--seconds N] [--timeout N] [--unlimited]\n"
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
    static bool (*const FLUSH[])(Front *, CoreError *) = { front_flush_tape, front_flush_disk,
                                                           front_flush_cart };
    Front f;
    CoreError err;
    size_t i;
    int result = EMU_EXIT_FAILED;
    if (!front_init(&f, o, &err)) {
        front_fini(&f);
        return emu_window_fail(&o->common, "ride-c64", err.message);
    }
    front_make_machine(&f, c64_model_find(front_setting_id(o, C64_SET_MACHINE)));
    if (o->file != NULL && !front_open(&f, o->file, NULL, &err)) {
        emu_window_fail(&o->common, "ride-c64", err.message);
    } else {
        if (!o->common.headless && !o->common.mute) {
            f.audio = emu_audio_open(&f.m->sound, "ride-c64");
        }
        result = emu_run(&o->common, &RUNNER, &f);
        for (i = 0; i < CORE_ARRAY_COUNT(FLUSH); i++) {        /* what was written goes back */
            if (!FLUSH[i](&f, &err)) {
                fprintf(stderr, "ride-c64: %s\n", err.message);
                result = EMU_EXIT_FAILED;
            }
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
    if (app_version_requested(APP_PROGRAM_RIDE_C64, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    if (!front_load_ui(&o.ui, &err)) {
        fprintf(stderr, "ride-c64: %s\n", err.message);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    if (emu_ui_describe_requested(&o.ui, "ride-c64", argc, argv)) {   /* for the IDE (D-135) */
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
