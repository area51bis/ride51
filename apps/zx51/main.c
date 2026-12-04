/*
 * apps/zx51/main.c - The ZX Spectrum emulator, standalone (D-028, D-050,
 * D-052 step 3).
 *
 * A Spectrum 48K or 128K, or a Pentagon 128, with a snapshot, a tape or a
 * disk if one is given: in
 * its window, an application of the ui library with its menus (the
 * screen, the keyboard and the sound at real speed; window.cpp), or
 * headless (the screen's text on stdout at the end). Either can be served
 * to a debugger instead.
 *
 * Usage: zx51 [options] [FILE]
 *   zx51 --version prints its version.
 *   FILE is a snapshot (.sna, .z80, .szx), loaded as it was saved (in the model
 *   it is of), or a tape (.tap, .tzx), put in the player: it loads when
 *   the ROM's loader starts it (LOAD "", or the 128K's Tape Loader;
 *   --auto-load types it); standard blocks load at once through the ROM
 *   (fast load), others play as pulses. Or a disk, put in drive A: a
 *   TR-DOS one (.trd, .scl, .fdi, .udi, .td0) of the Pentagon's Beta 128,
 *   a .dsk of the +3 (the model is made for it); --auto-load starts
 *   TR-DOS, which runs its "boot", or the +3's Loader, which loads its
 *   DISK program; its changes are written back to the file. Or a ZIP
 *   archive holding them: the first snapshot, tape or disk in it.
 *   --machine 48k|128k|plus2a|plus3|pentagon|inves  the model (default
 *                       48k; a snapshot's own wins; the +2A and +3, D-080;
 *                       the Pentagon 128 runs the 128K's ROMs and TR-DOS
 *                       5.03; the Inves Spectrum+, D-070)
 *   --roms ROMS         the ROMs (D-070), of those the model runs (each its
 *                       first by default): sinclair (48K, 128K, Pentagon),
 *                       spanish (48K, 128K), plus2, plus2-spanish,
 *                       plus2-french (128K), pentagon (the Pentagon's own),
 *                       inves (the Inves's), plus3, plus3-41, plus3-spanish
 *                       (+2A, +3)
 *   --rom-dir DIR       where the models' ROMs are (48.rom, 48es.rom,
 *                       128-0.rom, 128-1.rom, 128s.rom, p2.rom, p2s.rom,
 *                       p2f.rom, p2a41.rom, p2a40.rom, p2as.rom, pentagon.rom,
 *                       trdos.rom, inves.rom; default: data/zx
 *                       beside the program)
 *   --auto-load         with a tape: types what loads it when the ROM is
 *                       ready (LOAD "" on the 48K, Enter on the 128K's
 *                       menu); with a disk: boots it (TR-DOS runs its
 *                       "boot", the +3's Loader its DISK program)
 *   --late-timings      the ULA one T-state later (machines warmed up
 *                       differ; multicolor programs may be tuned for one;
 *                       nothing on the Pentagon)
 *   --ay-stereo mono|abc|acb   the AY's output (default mono)
 *   --input TEXT        keys typed (for a snapshot at once, else when BASIC
 *                       is ready): characters as the
 *                       keys that give them ("j" is LOAD in K mode, '"' is
 *                       SYMBOL SHIFT + P, "\n" is ENTER)
 *   --serial-out FILE   a device on the 128K's RS232/MIDI socket: the bytes
 *                       the Spectrum sends (LPRINT, LLIST, PLAY's MIDI)
 *                       written to FILE
 *   --serial-in FILE    the same device sends FILE's bytes as the Spectrum
 *                       asks for them (INKEY$ #3)
 *   --serial-baud N     the device's speed (default 9600, the ROM's; 31250
 *                       for MIDI)
 *   --kempston          a Kempston joystick interface (port 1Fh): the arrow
 *                       keys move its joystick, Left Alt fires
 *   --fast-load         standard blocks load at once through the ROM, and a
 *                       program loading runs at full speed (by default
 *                       tapes play as pulses, as on the machine)
 *   --issue2            an issue 2 board: with no tape, bit 6 of port FEh
 *                       reads 1 (programs of 1982-83 such as the original
 *                       Abu Simbel Profanation need it); default issue 3
 *   --seconds N         headless: emulated seconds it runs (default 10)
 *   --entry ADDR        debugging: run to ADDR (hex), the program's first
 *                       instruction, before the debugger takes it; without
 *                       it the machine waits where it is (a snapshot's PC,
 *                       or power on)
 *   and the options of every emulator (emu_front.h): --headless,
 *   --timeout, --unlimited, --mute, --style, --debug-port, --debug-token,
 *   --screenshot, --screenshot-at.
 * Exit status: 0; 124 when the host's time limit is reached headless; 125
 * when it cannot run (the reason on stderr).
 */
#include "zx51/app/zx51.h"

#include "app/dirs.h"
#include "app/version.h"
#include "core/alloc.h"
#include "core/path.h"
#include "plat/fs.h"
#include "plat/process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Options (the common ones: emu_options) ------------------------------------ */

static bool opt_machine(void *o, const char *v)
{
    ((Options *)o)->model = zx_model_find(v);
    return ((Options *)o)->model != NULL;
}

static bool opt_roms(void *o, const char *v)
{
    ((Options *)o)->roms_given = true;
    return zx_roms_of(v, &((Options *)o)->roms);
}

static bool opt_rom_dir(void *o, const char *v)
{
    ((Options *)o)->rom_dir = v;
    return true;
}

static bool opt_auto_load(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->auto_load = true;
    return true;
}

static bool opt_late(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->late = true;
    return true;
}

static bool opt_stereo(void *o, const char *v)
{
    return ay_stereo_of(v, &((Options *)o)->stereo);
}

static bool opt_fast_load(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->fast_load = true;
    return true;
}

static bool opt_issue2(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->issue2 = true;
    return true;
}

static bool opt_kempston(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->kempston = true;
    return true;
}

static bool opt_seconds(void *o, const char *v)
{
    ((Options *)o)->seconds = atof(v);
    return ((Options *)o)->seconds > 0;
}

static bool opt_entry(void *o, const char *v)
{
    char *end;
    long entry = strtol(v, &end, 16);
    ((Options *)o)->entry = entry;
    return *v != '\0' && (*end == '\0' || ((*end == 'h' || *end == 'H') && end[1] == '\0')) &&
           entry >= 0 && entry <= 0xFFFF;
}

static bool opt_serial_out(void *o, const char *v)
{
    ((Options *)o)->serial_out = v;
    return true;
}

static bool opt_serial_in(void *o, const char *v)
{
    ((Options *)o)->serial_in = v;
    return true;
}

static bool opt_serial_baud(void *o, const char *v)
{
    long baud = atol(v);
    ((Options *)o)->serial_baud = (uint32_t)baud;
    return baud >= 50 && baud <= 115200;
}

static const EmuOption OPTIONS[] = {
    { "--machine", true, opt_machine },      { "--rom-dir", true, opt_rom_dir },
    { "--fast-load", false, opt_fast_load }, { "--auto-load", false, opt_auto_load },
    { "--seconds", true, opt_seconds },      { "--entry", true, opt_entry },
    { "--issue2", false, opt_issue2 },       { "--late-timings", false, opt_late },
    { "--ay-stereo", true, opt_stereo },     { "--serial-out", true, opt_serial_out },
    { "--serial-in", true, opt_serial_in },  { "--serial-baud", true, opt_serial_baud },
    { "--kempston", false, opt_kempston },   { "--roms", true, opt_roms },
};

static void usage(void)
{
    fputs("usage: zx51 --version\n"
          "       zx51 [--headless] [--machine 48k|128k|plus2a|plus3|pentagon|inves]\n"
          "            [--roms ROMS]\n"
          "            [--rom-dir DIR] [--input TEXT]\n"
          "            [--auto-load] [--fast-load] [--issue2] [--late-timings] [--kempston]\n"
          "            [--ay-stereo mono|abc|acb]\n"
          "            [--serial-out FILE] [--serial-in FILE] [--serial-baud N]\n"
          "            [--seconds N] [--timeout N] [--unlimited] [--mute]\n"
          "            [--style retro|modern]\n"
          "            [--debug-port N [--debug-token TEXT] [--entry ADDR]]\n"
          "            [--screenshot FILE [--screenshot-at SECONDS]]\n"
          "            [SNAPSHOT | TAPE | DISK | ZIP]\n", stderr);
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
    const ZxModel *model = o->model != NULL ? o->model : &zx_model_48k;
    int result = EMU_EXIT_FAILED;
    memset(&f, 0, sizeof f);
    f.o = o;
    f.input = emu_input_unescape(o->common.input);
    f.issue2 = o->issue2;
    f.late = o->late;
    f.tape_traps = o->fast_load;
    f.stereo = o->stereo;
    f.kempston = o->kempston;
    f.roms = o->roms;
    if (o->roms_given && zx_model_rom_set(model, o->roms) == NULL) {
        fprintf(stderr, "zx51: the %s runs no %s ROMs\n", model->name, zx_roms_name(o->roms));
    } else if (!front_open_serial(&f, &err)) {
        fprintf(stderr, "zx51: %s\n", err.message);
    } else if (!front_make_machine(&f, model, &err)) {
        fprintf(stderr, "zx51: %s\n", err.message);
    } else {
        if (o->file != NULL && !front_open(&f, o->file, NULL, f.input, o->auto_load, &err)) {
            fprintf(stderr, "zx51: %s\n", err.message);
        } else {
            if (o->file == NULL && f.input[0] != '\0') {
                front_type_at_boot(&f, f.input);
            }
            if (!o->common.headless && !o->common.mute) {
                f.audio = emu_audio_open(&f.m->sound, "zx51");
            }
            result = run_front(&f);
        }
        if (!front_flush_disks(&f, &err)) {
            fprintf(stderr, "zx51: %s\n", err.message);
            result = EMU_EXIT_FAILED;
        }
    }
    fflush(stdout);
    emu_audio_close(f.audio);
    zx_machine_destroy(f.m);
    front_close_serial(&f);
    core_free(f.tape);
    core_free(f.input);
    front_close_disks(&f);
    return result;
}

int main(int argc, char **argv)
{
    Options o;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_ZX51, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof o);
    emu_options_init(&o.common);
    o.seconds = 10;
    o.entry = -1;
    o.serial_baud = ZX_SERIAL_DEFAULT_BAUD;
    if (!parse(argc, argv, &o)) {
        usage();
        return EMU_EXIT_FAILED;
    }
    return run(&o);
}
