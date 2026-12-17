/*
 * apps/z51c/main.c - The Z51 compiler on the command line (14-z51-language.md
 * §F step 5): what the IDE runs as the toolchain of Z51 programs, and any
 * other editor or script.
 *
 * Usage: z51c [options] FILE.z51
 *   -o FILE             the program: .sna (default: FILE.sna beside the
 *                       source), .tap (loaded by BASIC) or .bin; on the CPC
 *                       .cdt (RUN" loads it), .dsk (an AMSDOS disk with it),
 *                       .sna or .bin; on the MSX .rom (the default: a
 *                       cartridge), .cas (BLOAD"CAS:",R) or .bin; on the
 *                       Master System .sms, on the Game Gear .gg, on the SG-1000
 *                       and the SC-3000 .sg (a cartridge), on the ColecoVision .col,
 *                       on the NES .nes, on the C64 .prg (LOAD and RUN), on the SNES .sfc,
 *                       on the ZX81 .p (LOAD runs it), on the Atari .xex (DOS loads and runs it),
 *                       on the Game Boy .gb
 *   --machine zx48|zx128|cpc464|cpc6128|msx1|msx2|sms|gg|sg1000|sc3000|coleco|nes|c64|snes|zx81
 *             |atari|gb
 *   -O balanced|speed|size   (also -Obalanced, -Ospeed, -Osize; B-10)
 *   -D NAME[=N]         a #define (also -DNAME[=N])
 *   -I DIR              another folder where import and #include look
 *   --org ADDR          where the program starts (default 0x8000; the C64's 0x080D, the
 *                       Atari's 0x2000)
 *   --code rom|ram      the Master System's: its code in the cartridge's ROM
 *                       (the default; the variables in the RAM) or copied to
 *                       the RAM
 *   --mapper nrom|uxrom|mmc1|mmc3   the NES's cartridge (default nrom; bank { }
 *                       needs a mapper)
 *   --pointers near|far the SNES's pointers: 2 bytes (default), or 3 with
 *                       their bank (D-142)
 *   --lib DIR           the library's folder (default: data/z51/lib beside
 *                       the program): common/ for import "name", the
 *                       machines' modules as import "zx/name"
 *   --asm FILE          the assembly the compiler wrote
 *   --map FILE          the symbols: address, kind, size, file and calls
 *   --memory            what the program takes, on stdout
 *   --debug FILE        types, variables, functions, the line table and
 *                       each line's T-states (JSON)
 *   --deps FILE         the files the program was made from, as make reads
 *                       them ("program: file file..."; the IDE's builds)
 *   --symbols FILE      only read the program: its names (JSON); nothing is
 *                       built
 *   --unsaved PATH=FILE read PATH's text from FILE (an editor's text not
 *                       saved yet)
 *   --cache DIR         where the outputs of files through external commands
 *                       are kept (D-102; default .ride51/commands, in the
 *                       current folder, the project's); their commands are
 *                       looked for in its tools/, then RIDE51's, then the PATH
 *   -h, --help
 *   --version           the version (alone)
 * Messages on stderr as GCC writes them: "file:line:col: error: text".
 * Exit status: 0 built (or read, --symbols), 1 errors, 2 a wrong command
 * line or an output that cannot be written.
 */
#include "app/dirs.h"
#include "app/version.h"
#include "core/alloc.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"
#include "plat/process.h"
#include "z51/z51.h"
#include "z51/z51_runner.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_LIST 32

typedef struct Unsaved {
    const char *path, *file; /* PATH=FILE: path ends at the = (path_len) */
    size_t path_len;
} Unsaved;

typedef struct Options {
    const char *source, *output, *lib, *asm_out, *map, *debug, *symbols, *deps, *cache;
    Z51Options compiler; /* -O, -D, -I, --org, --machine: the library reads them */
    bool memory, help;
    Unsaved unsaved[MAX_LIST];
    int nunsaved;
} Options;

/* ---- Options ------------------------------------------------------------------- */

typedef bool (*OptionFn)(Options *o, const char *value);

static bool opt_output(Options *o, const char *v)
{
    o->output = v;
    return true;
}

static bool opt_lib(Options *o, const char *v)
{
    o->lib = v;
    return true;
}

static bool opt_asm(Options *o, const char *v)
{
    o->asm_out = v;
    return true;
}

static bool opt_map(Options *o, const char *v)
{
    o->map = v;
    return true;
}

static bool opt_memory(Options *o, const char *v)
{
    CORE_UNUSED(v);
    o->memory = true;
    return true;
}

static bool opt_debug(Options *o, const char *v)
{
    o->debug = v;
    return true;
}

static bool opt_deps(Options *o, const char *v)
{
    o->deps = v;
    return true;
}

static bool opt_symbols(Options *o, const char *v)
{
    o->symbols = v;
    return true;
}

static bool opt_unsaved(Options *o, const char *v)
{
    const char *eq = strchr(v, '=');
    if (!eq || eq == v || !eq[1] || o->nunsaved == MAX_LIST) {
        return false;
    }
    o->unsaved[o->nunsaved].path = v, o->unsaved[o->nunsaved].file = eq + 1;
    o->unsaved[o->nunsaved].path_len = (size_t)(eq - v);
    o->nunsaved++;
    return true;
}

static bool opt_cache(Options *o, const char *v)
{
    o->cache = v;
    return true;
}

static bool opt_help(Options *o, const char *v)
{
    CORE_UNUSED(v);
    o->help = true;
    return true;
}

/* an option of the command line's own (the compiler's are z51_options_parse's): its name,
 * whether a value follows as the next word */
static const struct {
    const char *name;
    bool value;
    OptionFn fn;
} OPTIONS[] = {
    { "-o", true, opt_output },         { "--lib", true, opt_lib },
    { "--asm", true, opt_asm },
    { "--map", true, opt_map },         { "--memory", false, opt_memory },
    { "--debug", true, opt_debug },
    { "--deps", true, opt_deps },     { "--symbols", true, opt_symbols },
    { "--unsaved", true, opt_unsaved }, { "--cache", true, opt_cache },
    { "-h", false, opt_help },
    { "--help", false, opt_help },
};

static void usage(FILE *f)
{
    fputs("usage: z51c [options] FILE.z51\n"
          "  -o FILE             the program: .sna (default), .tap, .bin; .cdt, .dsk (CPC);\n"
          "                      .rom (default), .cas (MSX); .sms (Master System);\n"
          "                      .gg (Game Gear); .sg (SG-1000, SC-3000); .col (ColecoVision);\n"
          "                      .nes (NES); .prg (C64); .sfc (SNES); .p (ZX81); .xex (Atari);\n"
          "                      .gb (Game Boy)\n"
          "  --machine zx48|zx128|cpc464|cpc6128|msx1|msx2|sms|gg|sg1000|sc3000|coleco|nes|c64\n"
          "            |snes|zx81|atari|gb\n"
          "  -O balanced|speed|size\n"
          "  -D NAME[=N]         a #define\n"
          "  -I DIR              also look there for import and #include\n"
          "  --org ADDR          where the program starts (default 0x8000; C64: 0x080D;\n"
          "                      ZX81: 0x4082; Atari: 0x2000)\n"
          "  --code rom|ram      where the code runs (Master System: rom by default)\n"
          "  --mapper NAME       the NES's cartridge: nrom (default), uxrom, mmc1, mmc3\n"
          "  --pointers near|far the SNES's pointers: 2 bytes (default), or 3 with a bank\n"
          "  --lib DIR           the library's folder (default: data/z51/lib beside z51c)\n"
          "  --asm FILE          the assembly the compiler wrote\n"
          "  --map FILE          the symbols: address, kind, size, file and calls\n"
          "  --memory            what the program takes\n"
          "  --debug FILE        types, variables, functions, lines and T-states (JSON)\n"
          "  --deps FILE         the files it was made from, as make reads them\n"
          "  --symbols FILE      only read the program: its names (JSON)\n"
          "  --unsaved PATH=FILE read PATH's text from FILE\n"
          "  --cache DIR         external commands' outputs (default .ride51/commands)\n"
          "  -h, --help\n"
          "  --version\n",
          f);
}

/* false, said on stderr, when the command line is wrong */
static bool parse(Options *o, int argc, char **argv)
{
    memset(o, 0, sizeof *o);
    z51_options_init(&o->compiler);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        bool found = false;
        char err[160];
        int took = z51_options_parse(&o->compiler, argc, (const char *const *)argv, i, err,
                                     sizeof err);
        if (took < 0) {
            fprintf(stderr, "z51c: %s\n", err);
            return false;
        }
        if (took > 0) {
            i += took - 1;
            continue;
        }
        if (a[0] != '-' || !a[1]) {
            if (o->source) {
                fprintf(stderr, "z51c: one source file, not %s and %s\n", o->source, a);
                return false;
            }
            o->source = a;
            continue;
        }
        for (size_t k = 0; k < CORE_ARRAY_COUNT(OPTIONS) && !found; k++) {
            const char *value = NULL;
            if (strcmp(a, OPTIONS[k].name)) {
                continue;
            }
            if (OPTIONS[k].value && ++i >= argc) {
                fprintf(stderr, "z51c: %s needs a value\n", a);
                return false;
            }
            value = OPTIONS[k].value ? argv[i] : NULL;
            found = true;
            if (!OPTIONS[k].fn(o, value)) {
                fprintf(stderr, "z51c: %s %s: not a value it takes\n", OPTIONS[k].name,
                        value ? value : "");
                return false;
            }
        }
        if (!found) {
            fprintf(stderr, "z51c: unknown option %s\n", a);
            return false;
        }
    }
    if (!o->source && !o->help) {
        fprintf(stderr, "z51c: no source file\n");
        return false;
    }
    return true;
}

/* ---- Files --------------------------------------------------------------------- */

/* the compiler's reader: the file, or the one --unsaved gives for it (user: the options) */
static char *read_source(void *user, const char *path, size_t *length)
{
    const Options *reading = (const Options *)user;
    char *data = NULL;
    for (int i = 0; i < reading->nunsaved; i++) {
        const Unsaved *u = &reading->unsaved[i];
        if (strlen(path) == u->path_len && !strncmp(u->path, path, u->path_len)) {
            path = u->file;
        }
    }
    return plat_file_read_all(path, &data, length, NULL) == CORE_STATUS_OK ? data : NULL;
}

static bool write_file(const char *path, const void *data, size_t size)
{
    CoreError err;
    if (plat_file_write_atomic(path, data, size, &err) != CORE_STATUS_OK) {
        fprintf(stderr, "z51c: %s: %s\n", path, err.message);
        return false;
    }
    return true;
}

static bool write_text(const char *path, char *text)
{
    bool ok = text && write_file(path, text, strlen(text));
    core_free(text);
    return ok;
}

/* the library's folders: --lib, or data/z51/lib beside the program; common/ (import "graphics")
 * and the library itself (a machine's module with its folder: import "zx/rom", D-101) */
static void add_library(Z51 *r, const Options *o)
{
    CoreStrBuf dir;
    size_t base;
    core_strbuf_init(&dir);
    if (o->lib) {
        core_strbuf_append_cstr(&dir, o->lib);
    } else if (app_dir(APP_DIR_DATA, "z51c", &dir, NULL) == CORE_STATUS_OK) {
        core_path_append(&dir, CORE_STR_LIT("z51/lib"));
    }
    base = dir.len;
    core_path_append(&dir, CORE_STR_LIT("common"));
    z51_add_library(r, core_strbuf_cstr(&dir));
    core_strbuf_truncate(&dir, base);
    z51_add_library(r, core_strbuf_cstr(&dir));
    core_strbuf_fini(&dir);
}

static void print_messages(const Z51 *r)
{
    for (size_t i = 0; i < z51_message_count(r); i++) {
        const Z51Message *m = z51_message_at(r, i);
        const char *kind = m->info ? "info" : m->warning ? "warning" : "error";
        int line = m->line, col = m->col, file = z51_file_on_disk(r, m->file_id, &line, &col);
        if (m->line > 0 && file != m->file_id) {   /* in a command's output: at its #include */
            fprintf(stderr, "%s:%d:%d: %s: %s, line %d: %s\n", z51_file_name(r, file), line,
                    col > 0 ? col : 1, kind, m->file, m->line, m->text);
        } else if (m->line > 0) {
            fprintf(stderr, "%s:%d:%d: %s: %s\n", m->file, m->line, m->col > 0 ? m->col : 1, kind,
                    m->text);
        } else {
            fprintf(stderr, "%s: %s: %s\n", m->file[0] ? m->file : "z51c", kind, m->text);
        }
    }
}

/* a path as make reads it: blanks escaped */
static void make_word(CoreStrBuf *out, const char *path)
{
    for (; *path; path++) {
        if (*path == ' ' || *path == '\t' || *path == '#') {
            core_strbuf_append_char(out, '\\');
        }
        core_strbuf_append_char(out, *path);
    }
}

/* "program: every file read", as make reads it (a command's input, not its output) */
static bool write_deps(const Z51 *r, const Z51CommandRunner *runner, const Options *o,
                       const char *program)
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    make_word(&text, program);
    core_strbuf_append_char(&text, ':');
    for (size_t i = 0; i < z51_file_count(r); i++) {
        if (!z51_file_is_output(r, (int)i)) {
            core_strbuf_append_cstr(&text, " \\\n  ");
            make_word(&text, z51_file_name(r, (int)i));
        }
    }
    for (size_t i = 0; i < z51_runner_input_count(runner); i++) {
        core_strbuf_append_cstr(&text, " \\\n  ");
        make_word(&text, z51_runner_input(runner, i));
    }
    core_strbuf_append_char(&text, '\n');
    return write_text(o->deps, core_strbuf_detach(&text));
}

/* the program's name: its source file's, without the extension */
static void program_name(const Options *o, char *name, size_t cap)
{
    CoreStr src = core_path_filename(core_str_from_cstr(o->source));
    snprintf(name, cap, "%.*s", (int)src.len, src.ptr);
    if (strchr(name, '.')) {
        *strchr(name, '.') = 0;
    }
}

/* the program in the format its name asks for */
static bool write_program(const Z51 *r, const Z51CommandRunner *runner, const Options *o)
{
    CoreStrBuf path;
    CoreStr ext;
    uint8_t *data = NULL;
    size_t size = 0;
    bool ok = true;
    core_strbuf_init(&path);
    if (o->output) {
        core_strbuf_append_cstr(&path, o->output);
    } else { /* the source's name beside it, the machine's first format (.sna, .rom) */
        CoreStr src = core_str_from_cstr(o->source);
        CoreStr old = core_path_extension(src); /* (without its dot) */
        const char *formats = z51_machine_profile(r)->outputs;
        core_strbuf_append(&path, src.ptr, src.len - (old.len ? old.len + 1 : 0));
        core_strbuf_append_char(&path, '.');
        core_strbuf_append(&path, formats, strcspn(formats, ";"));
    }
    ext = core_path_extension(core_strbuf_view(&path));
    {
        char format[8], name[64], why[200];
        size_t n = CORE_MIN(ext.len, sizeof format - 1);
        for (size_t k = 0; k < n; k++) {
            format[k] = (char)tolower((unsigned char)ext.ptr[k]);
        }
        format[n] = 0;
        program_name(o, name, sizeof name);
        if (!z51_make_output(r, format, name, &data, &size, why, sizeof why)) {
            fprintf(stderr, "z51c: %s: %s\n", path.data, why);
            ok = false;
        }
    }
    ok = ok && size && write_file(core_strbuf_cstr(&path), data, size);
    if (ok && o->deps) {
        ok = write_deps(r, runner, o, core_strbuf_cstr(&path));
    }
    core_free(data);
    core_strbuf_fini(&path);
    return ok;
}

/* ---- The compilation ----------------------------------------------------------- */

static int run(const Options *o)
{
    Z51 *r = z51_create(read_source, (void *)o);
    bool ok;
    int status = 0;
    CoreStrBuf tools;
    core_strbuf_init(&tools);
    bool has_tools = app_dir(APP_DIR_TOOLS, "z51c", &tools, NULL) == CORE_STATUS_OK;
    /* --symbols only reads: the commands' outputs a build left */
    Z51CommandRunner *runner =
        z51_runner_create(NULL, has_tools ? core_strbuf_cstr(&tools) : NULL,
                          o->cache ? o->cache : ".ride51/commands",
                          o->symbols ? "its commands' output is made by a build" : NULL);
    core_strbuf_fini(&tools);
    z51_set_runner(r, z51_runner_run, runner);
    z51_options_apply(r, &o->compiler); /* its -I before the library */
    add_library(r, o);
    if (o->symbols) { /* only read: the names, also with errors */
        ok = z51_analyze_file(r, o->source) && z51_error_count(r) == 0;
        print_messages(r);
        status = !write_text(o->symbols, z51_symbols_json(r)) ? 2 : ok ? 0 : 1;
        z51_destroy(r);
        z51_runner_destroy(runner);
        return status;
    }
    {
        char name[64];
        program_name(o, name, sizeof name);
        z51_set_name(r, name);   /* (a CPC's banks are loaded from files of that name) */
    }
    ok = z51_compile_file(r, o->source);
    print_messages(r);
    if (o->asm_out && !write_text(o->asm_out, core_str_dup(z51_listing(r)))) {
        status = 2;
    }
    if (ok) {
        if (o->map && !write_text(o->map, z51_make_map(r))) {
            status = 2;
        }
        if (o->debug && !write_text(o->debug, z51_debug_json(r))) {
            status = 2;
        }
        if (o->memory) {
            char summary[1024];
            z51_memory_summary(r, summary, sizeof summary);
            fputs(summary, stdout);
        }
        if (!write_program(r, runner, o)) {
            status = 2;
        }
    }
    z51_destroy(r);
    z51_runner_destroy(runner);
    return !ok ? 1 : status;
}

int main(int argc, char **argv)
{
    Options o;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_Z51C, argc, argv)) {
        return 0;
    }
    if (!parse(&o, argc, argv)) {
        usage(stderr);
        return 2;
    }
    if (o.help) {
        usage(stdout);
        return 0;
    }
    return run(&o);
}
