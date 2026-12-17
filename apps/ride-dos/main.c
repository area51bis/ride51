/*
 * apps/ride-dos/main.c - The PC emulator, standalone (D-028, D-050, 07 §9).
 *
 * Runs one DOS program on a 386 with the HLE BIOS and DOS, drives mounted
 * from host directories: in its window, an application of the ui library
 * with its menus (the screen, the keyboard and mouse, at real speed;
 * window.cpp), or headless (what the program writes to CON on stdout).
 * Either can be served to a debugger instead of running at once.
 *
 * Usage: ride-dos [options] [PROGRAM [ARGUMENT...]]
 *   ride-dos --version prints its version.
 *   ride-dos --describe prints its settings as JSON (D-135, for the IDE).
 *   PROGRAM is a DOS path ("GAME.EXE", "C:\BIN\TOOL.COM"); the arguments
 *   make its command tail. A bare name that is exactly a file's in the
 *   current drive's host directory runs that file by its 8.3 name, so
 *   "game.exe" beside "GAME.EXE" runs game.exe (as GAME~1.EXE) where DOS
 *   alone would take GAME.EXE. The window closes when the program ends.
 *   Without a program the DOS's shell runs (C:\COMMAND.COM, its prompt;
 *   C:'s root is the DOS's own unless --mount C=DIR) until EXIT; in the
 *   window File > Open program... and File > Drives... mount directories
 *   (window.cpp).
 *   --headless          no window: CON on stdout, the limits below apply
 *   --mount X=DIR       host directory DIR as drive X: (default: C= the
 *                       current directory); repeatable
 *   --read-only X       drive X: cannot be written
 *   --drive X           the current drive (default C:, or the first mounted)
 *   --open FILE         without PROGRAM: a program of the host, run from the
 *                       shell as File > Open program... does (its directory
 *                       mounted at C:\NAME, then C:, CD \NAME and its name
 *                       run by the shell, unseen)
 *   --input TEXT        keys typed as the program runs ("\n" is Enter, "\w" a
 *                       second's wait before the rest, for a program that
 *                       reads its keys later)
 *   --max-seconds N     headless: emulated time allowed (default 60)
 *   --timeout N         headless: host time allowed, seconds (default 60)
 *   --unlimited         in the window: as fast as possible, not real time
 *   --mute              in the window: no sound
 *   --style NAME        the window's style: retro (default) or modern
 *   --cpu MODEL         the CPU: 386 (the default: a 386 DX with its 387)
 *                       or 486 (a 486 DX)
 *   --mhz N             CPU clock: 8, 12, 16, 25 (the default), 33, 40, 50,
 *                       66 or 100
 *   --ram KB            memory: 640, 1024, 2048, 4096, 8192, 16384 (the
 *                       default), 32768 or 65536
 *   --emm386 MODE       for this run, whatever CONFIG.SYS says (D-059):
 *                       the EMM386 equivalent: ram (the default: EMS 4.0
 *                       with its frame at E000h, VCPI, upper memory; the
 *                       DOS in V86 mode), noems (VCPI and more upper
 *                       memory, no EMS) or none (the DOS in real mode, for
 *                       programs that take the machine over themselves)
 *   --no-dpmi           for this run: no built-in DPMI host (extenders
 *                       then use VCPI, XMS or raw switches)
 *   --video CARD        the video adapter: svga (the default: an S3 Trio64
 *                       with 4 MB and VBE 2.0), vga, ega, cga, mda or hercules
 *   --monitor KIND      the CGA's monitor: rgb (the default), composite (the
 *                       old card's signal) or composite-new (the new card's)
 *   --sound CARD        the sound card: sb16 (the default), sbpro2, sbpro,
 *                       sb2, adlib or none (the PC speaker alone)
 *   --debug-port N      serve the RIDE51 debug protocol on 127.0.0.1:N (0: a
 *                       port the system chooses) instead of running at once;
 *                       the first line on stderr says "ride-dos: debug port N".
 *                       The machine waits, stopped at the program's first
 *                       instruction, for the debugger (D-050, 08 §3)
 *   --debug-token TEXT  the token a debugger must give
 *   --screenshot FILE   save the window (headless: the adapter's picture at its
 *                       own size) as a PNG image after --screenshot-at
 *                       emulated seconds (default 2), then end
 * The DOS boots with config/ride-dos/CONFIG.SYS (its memory managers, FILES,
 * DOS=, ...; without it HIMEM, EMM386 RAM and the DPMI host) and runs
 * config/ride-dos/AUTOEXEC.BAT, then PROGRAM, as DOSBox does (D-059); both
 * are C:\CONFIG.SYS and C:\AUTOEXEC.BAT to the DOS.
 * Exit status: the program's exit code; 124 when a limit is reached;
 * 125 when it cannot run (the reason on stderr, and in a message box in its window).
 */
#include "ride-dos/app/ride_dos.h"

#include "app/clock.h"
#include "app/dirs.h"
#include "app/version.h"
#include "core/alloc.h"
#include "core/path.h"
#include "emu/window/emu_window_fail.h"
#include "plat/process.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- Options (the common ones: emu_options) ------------------------------------ */

static int drive_letter(const char *text)
{
    char c = text[0];
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    return c >= 'A' && c <= 'Z' && (text[1] == '\0' || text[1] == ':' || text[1] == '=')
               ? c - 'A' : -1;
}

static bool opt_max(void *o, const char *v)
{
    ((Options *)o)->max_seconds = atof(v);
    return true;
}

static bool opt_mount(void *o, const char *v)
{
    int drive = drive_letter(v);
    if (drive < 0 || v[1] != '=') {
        return false;
    }
    ((Options *)o)->dos.drives[drive].host_dir = v + 2;
    return true;
}

static bool opt_read_only(void *o, const char *v)
{
    int drive = drive_letter(v);
    if (drive >= 0) {
        ((Options *)o)->dos.drives[drive].read_only = true;
    }
    return drive >= 0;
}

static bool opt_open(void *o, const char *v)
{
    ((Options *)o)->open = v;
    return true;
}

static bool opt_drive(void *o, const char *v)
{
    int drive = drive_letter(v);
    if (drive >= 0) {
        ((Options *)o)->dos.current_drive = (unsigned)drive;
    }
    return drive >= 0;
}

static bool opt_emm(void *o, const char *v)
{
    static const struct { const char *name; DosEmmMode mode; } MODES[] = {
        { "ram", DOS_EMM_EMS }, { "noems", DOS_EMM_NOEMS }, { "none", DOS_EMM_NONE },
    };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MODES); i++) {
        if (strcmp(v, MODES[i].name) == 0) {
            ((Options *)o)->dos.emm = MODES[i].mode;
            ((Options *)o)->dos.memory_fixed = true;
            return true;
        }
    }
    return false;
}

static bool opt_no_dpmi(void *o, const char *v)
{
    CORE_UNUSED(v);
    ((Options *)o)->dos.without_dpmi = true;
    ((Options *)o)->dos.memory_fixed = true;
    return true;
}

/* the program's own; its settings (data/emulators/ride-dos.json) are read through common.ui */
static const EmuOption OPTIONS[] = {
    { "--mount", true, opt_mount },         { "--read-only", true, opt_read_only },
    { "--drive", true, opt_drive },         { "--max-seconds", true, opt_max },
    { "--open", true, opt_open },           { "--emm386", true, opt_emm },
    { "--no-dpmi", false, opt_no_dpmi },
};

/* A bare PROGRAM that is exactly the host's name of a file in the current
 * drive's directory: that file, by the 8.3 name DOS gives it (two host
 * names that differ only in case have different DOS names). */
static void host_program(Options *o)
{
    const char *program = o->dos.program;
    const char *dir = o->dos.drives[o->dos.current_drive].host_dir;
    if (program != NULL && dir != NULL && strpbrk(program, ":\\/") == NULL &&
        dos_short_name(dir, program, o->program83)) {
        o->dos.program = o->program83;
    }
}

static void usage(void)
{
    fputs("usage: ride-dos --version\n"
          "       ride-dos --describe\n"
          "       ride-dos [--headless] [--mount X=DIR]... [--read-only X] [--drive X]\n"
          "             [--open FILE]\n"
          "             [--input TEXT] [--max-seconds N] [--timeout N] [--unlimited]\n"
          "             [--mute] [--style retro|modern] [--cpu 386|486] [--mhz N] [--ram KB]\n"
          "             [--emm386 ram|noems|none] [--no-dpmi]\n"
          "             [--video svga|vga|ega|cga|mda|hercules]\n"
          "             [--monitor rgb|composite|composite-new]\n"
          "             [--sound sb16|sbpro2|sbpro|sb2|adlib|none]\n"
          "             [--debug-port N [--debug-token TEXT]]\n"
          "             [--screenshot FILE [--screenshot-at SECONDS]]\n"
          "             [PROGRAM [ARGUMENT...]]   (none: the shell; a debugger needs one)\n",
          stderr);
}

/* The options, the program and its arguments (the command tail). */
static bool parse(int argc, char **argv, Options *o)
{
    int i = emu_options_parse(argc, argv, &o->common, OPTIONS, CORE_ARRAY_COUNT(OPTIONS), o);
    if (i < 0) {
        return false;
    }
    if (i >= argc) {   /* the shell; a debugger needs a program */
        return o->common.debug_port < 0;
    }
    if (o->open != NULL) {
        return false;      /* --open runs from the shell: no PROGRAM */
    }
    o->dos.program = argv[i++];
    for (; i < argc; i++) {
        bool quote = strchr(argv[i], ' ') != NULL;
        if (o->arguments.len > 0) {
            core_strbuf_append_char(&o->arguments, ' ');
        }
        if (quote) {
            core_strbuf_append_char(&o->arguments, '"');
        }
        core_strbuf_append_cstr(&o->arguments, argv[i]);
        if (quote) {
            core_strbuf_append_char(&o->arguments, '"');
        }
    }
    return true;
}

/* ---- The DOS's callbacks ------------------------------------------------------ */

static void console(void *user, const uint8_t *bytes, size_t count)
{
    Front *f = (Front *)user;
    if (f->o->common.headless) {
        fwrite(bytes, 1, count, stdout);
    }
    if (f->server != NULL) {
        rdp_server_output(f->server, bytes, count);
    }
}

/* The program is about to start: when debugging, a breakpoint at its first
 * instruction stops the machine there for the debugger. */
static void started(void *user, const char *name, uint16_t psp, uint16_t image)
{
    Front *f = (Front *)user;
    const X86State *s = x86_cpu_state_const(f->m->cpu);
    uint32_t entry = s->seg[X86_CS].base + s->eip;
    CORE_UNUSED(psp);
    f->started = true;
    f->image = image;
    snprintf(f->name, sizeof(f->name), "%s", name);
    if (f->o->common.debug_port >= 0) {
        x86_cpu_set_breakpoints(f->m->cpu, &entry, 1);
    }
}

/* Runs the program, or serves it to the debugger, headless or in the
 * window; the exit status. */
static int run_front(Front *f)
{
    const EmuOptions *o = &f->o->common;
    if (o->debug_port >= 0) {
        if (!debug_start(f)) {
            debug_end(f);
            return EMU_EXIT_FAILED;
        }
        if (o->screen != NULL) {
            if (!run_integrated(f)) {
                debug_end(f);
                return EMU_EXIT_FAILED;
            }
        } else if (o->headless) {
            while (rdp_server_serve(f->server, 50)) {
            }
        } else {
            window_run(f);
        }
        return debug_end(f);
    }
    return o->headless ? run_headless(f) : window_run(f);
}

/* ---- Main ---------------------------------------------------------------------- */

/* CONFIG.SYS and AUTOEXEC.BAT: ride-dos's own, in config/ride-dos/ (D-029, D-059). */
static void boot_files(Options *o)
{
    CoreStrBuf dir;
    core_strbuf_init(&dir);
    if (app_dir(APP_DIR_CONFIG, "ride-dos", &dir, NULL) == CORE_STATUS_OK) {
        core_strbuf_append_cstr(&o->config_sys, dir.data);
        core_path_append(&o->config_sys, core_str_from_cstr("CONFIG.SYS"));
        core_strbuf_append_cstr(&o->autoexec_bat, dir.data);
        core_path_append(&o->autoexec_bat, core_str_from_cstr("AUTOEXEC.BAT"));
        o->dos.config_sys = o->config_sys.data;
        o->dos.autoexec_bat = o->autoexec_bat.data;
    }
    core_strbuf_fini(&dir);
}

/* --open: the program's commands are typed first, then --input. */
static bool open_first(Front *f, const char *host_path, CoreError *err)
{
    char *rest = core_str_dup(f->next);
    bool ok;
    f->next = "";
    ok = front_open(f, host_path, err);
    front_type(f, rest);
    core_free(rest);
    return ok;
}

static int run(Options *o)
{
    PcConfig config;
    Front f;
    CoreError err;
    int result;
    memset(&config, 0, sizeof(config));
    memset(&f, 0, sizeof(f));
    if (app_fonts_load(&err) != CORE_STATUS_OK) {   /* the BIOS's and the text modes' */
        return emu_window_fail(&o->common, "ride-dos", err.message);
    }
    f.o = o;
    config.cpu = o->cpu;
    config.cpu_hz = (uint64_t)o->mhz * 1000000u;
    config.ram_kb = o->ram_kb;
    config.video = o->video;
    config.monitor = o->monitor;
    config.sound_card = o->sound;
    config.rtc_start = app_local_seconds(&o->dos.utc_offset);
    f.input = emu_input_unescape(o->common.input);
    f.next = f.input;
    f.m = pc_machine_create(&config);
    front_joysticks_init(&f);
    if (!o->common.headless && !o->common.mute) {
        f.audio = emu_audio_open(&f.m->sound, "ride-dos");
    }
    f.bios = bios_create(f.m);
    o->dos.arguments = o->arguments.data != NULL ? o->arguments.data : "";
    o->dos.console = console;
    o->dos.console_user = &f;
    o->dos.started = started;
    if (dos_create(f.m, f.bios, &o->dos, &f.dos, &err) != CORE_STATUS_OK) {
        result = emu_window_fail(&o->common, "ride-dos", err.message);
    } else if (o->open != NULL && !open_first(&f, o->open, &err)) {
        result = emu_window_fail(&o->common, "ride-dos", err.message);
    } else {
        result = run_front(&f);
    }
    fflush(stdout);
    emu_audio_close(f.audio);
    dos_destroy(f.dos);
    bios_destroy(f.bios);
    front_joysticks_fini(&f);
    pc_machine_destroy(f.m);
    core_free(f.input);
    return result;
}

int main(int argc, char **argv)
{
    Options o;
    CoreError err;
    int result;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_RIDE_DOS, argc, argv)) {
        return 0;
    }
    memset(&o, 0, sizeof(o));
    emu_options_init(&o.common);
    if (!front_load_ui(&o.ui, &err)) {
        fprintf(stderr, "ride-dos: %s\n", err.message);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    if (emu_ui_describe_requested(&o.ui, "ride-dos", argc, argv)) {   /* for the IDE (D-135) */
        emu_ui_fini(&o.ui);
        return 0;
    }
    o.common.ui = &o.ui;
    o.max_seconds = 60;
    o.dos.current_drive = 2;
    o.dos.emm = DOS_EMM_EMS;   /* DEVICE=EMM386.EXE RAM, as most PCs booted */
    core_strbuf_init(&o.arguments);
    core_strbuf_init(&o.config_sys);
    core_strbuf_init(&o.autoexec_bat);
    if (!parse(argc, argv, &o)) {
        usage();
        core_strbuf_fini(&o.arguments);
        emu_ui_fini(&o.ui);
        return EMU_EXIT_FAILED;
    }
    front_apply_settings(&o);
    if (o.dos.program != NULL && o.dos.drives[2].host_dir == NULL) {   /* where it is */
        unsigned i;
        bool any = false;
        for (i = 0; i < DOS_DRIVES; i++) {
            any |= o.dos.drives[i].host_dir != NULL;
        }
        if (!any) {
            o.dos.drives[2].host_dir = ".";
        }
    }
    host_program(&o);
    boot_files(&o);
    result = run(&o);
    core_strbuf_fini(&o.arguments);
    core_strbuf_fini(&o.config_sys);
    core_strbuf_fini(&o.autoexec_bat);
    emu_ui_fini(&o.ui);
    return result;
}
