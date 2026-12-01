#include "ide/tools/IDETools.h"

#include "app/config_store.h"
#include "core/json.h"
#include "core/path.h"
#include "core/template.h"
#include "ide/build/IDEToolchains.h"
#include "ide/tools/IDEToolManifest.h"
#include "plat/fs.h"
#include "plat/process.h"

#include <string.h>

/* ---- The built-in tools ------------------------------------------------- */

/* Open Watcom's own snapshot (a dated build, never Current-build, D-054)
 * holds every host's programs; each host keeps its own and what all share. */
#define WATCOM_URL                                                                          \
    "https://github.com/open-watcom/open-watcom-v2/releases/download/2026-11-01-Build/" \
    "ow-snapshot.tar.xz"
#define WATCOM_SHA256 "89e90b7544cf3ea4a38124ec4c104a5027f31101405d7115c3f833daa465bb48"
#define WATCOM_SIZE   150225124u
/* The DOS extenders protected-mode programs use (binw/, DOS programs):
 * DOS/4GW runs beside the program, PMODE/W is bound into it; their
 * documents hold their licences. */
#define WATCOM_EXTENDERS "binw/dos4gw.exe", "binw/dos4gw.doc", "binw/pmodew.exe", \
                         "binw/pmodew.doc"
#define WATCOM_SHARED "eddat/", "h/", "lib286/", "lib386/", "license.txt", "readme.txt", \
                      WATCOM_EXTENDERS

static const char *const WATCOM_KEEP_LINUX_X64[] = { "binl64/", WATCOM_SHARED, NULL };
static const char *const WATCOM_KEEP_LINUX_ARM64[] = { "arml64/", WATCOM_SHARED, NULL };
static const char *const WATCOM_KEEP_WINDOWS_X64[] = { "binnt64/", WATCOM_SHARED, NULL };

static const IDEToolDownload WATCOM_DOWNLOADS[] = {
    { WATCOM_URL, WATCOM_SHA256, WATCOM_SIZE, IDE_TOOL_TAR_XZ, "", WATCOM_KEEP_LINUX_X64 },
    { WATCOM_URL, WATCOM_SHA256, WATCOM_SIZE, IDE_TOOL_TAR_XZ, "", WATCOM_KEEP_LINUX_ARM64 },
    { WATCOM_URL, WATCOM_SHA256, WATCOM_SIZE, IDE_TOOL_TAR_XZ, "", WATCOM_KEEP_WINDOWS_X64 },
};

static const IDEToolHost WATCOM_HOSTS[] = {
    { "linux-x64", "binl64", &WATCOM_DOWNLOADS[0] },
    { "linux-arm64", "arml64", &WATCOM_DOWNLOADS[1] },
    { "windows-x64", "binnt64", &WATCOM_DOWNLOADS[2] },
};

static const char *const WATCOM_ENVIRONMENT[] = {
    "WATCOM=${root}",
    "INCLUDE=${root}/h",
    "EDPATH=${root}/eddat",
    "PATH=${bin}${pathsep}${root}/binw${pathsep}${env:PATH}",   /* binw: PMODE/W's stub */
    NULL,
};

/* Our own Linux builds (D-054): a file in the repository ride51-tools,
 * named after the tool and its version (and a packing revision when the
 * same version was packed again: "2.5-1"), built by scripts/ride51-tools;
 * each is the tool's root as it is installed (programs in bin/). */
#define RIDE51_TOOLS_URL(tool, version) \
    "https://github.com/area51bis/ride51-tools/raw/main/" tool "-" version "-linux-x64.tar.xz"

/* NASM: its authors' Windows build has the programs at its root. */
static const IDEToolDownload NASM_DOWNLOADS[] = {
    { RIDE51_TOOLS_URL("nasm", "3.02"),
      "0496089746e0f15525f2af1cecde3d8fe78cf8a7b44ddad6e5f7a74b8937af64", 380500u,
      IDE_TOOL_TAR_XZ, "", NULL },
    { "https://www.nasm.us/pub/nasm/releasebuilds/3.02/win64/nasm-3.02-win64.zip",
      "161d0bfaff53c2f9e9f3e69fd0672323ebabafd1268976a5cec11be92a19aee7", 641314u,
      IDE_TOOL_ZIP, "nasm-3.02", NULL },
};

static const IDEToolHost NASM_HOSTS[] = {
    { "linux-x64", "bin", &NASM_DOWNLOADS[0] },
    { "windows-x64", "", &NASM_DOWNLOADS[1] },
};

/* SjASMPlus: its authors' Windows build has the program at its root, with
 * its documentation and examples. */
static const IDEToolDownload SJASMPLUS_DOWNLOADS[] = {
    { RIDE51_TOOLS_URL("sjasmplus", "1.24.0"),
      "6bb480fb18756bd9a7f59cb50cb4baddab39a3ceda37d76cd161849a27ab4cef", 643452u,
      IDE_TOOL_TAR_XZ, "", NULL },
    { "https://github.com/z00m128/sjasmplus/releases/download/v1.24.0/"
      "sjasmplus-1.24.0.win.zip",
      "7e1f8840842039bdb97e51a59abda2e5c25a9da160097e8f79a62583ab72d0e0", 737953u,
      IDE_TOOL_ZIP, "sjasmplus-1.24.0.win", NULL },
};

static const IDEToolHost SJASMPLUS_HOSTS[] = {
    { "linux-x64", "bin", &SJASMPLUS_DOWNLOADS[0] },
    { "windows-x64", "", &SJASMPLUS_DOWNLOADS[1] },
};

/* z88dk: the authors' Windows build is their whole tree; what zcc uses is
 * kept, the same as our Linux build holds (appmake's snapshots too: a .sna
 * is made from them). Ours is packed again as 2.5-1 (src/appmake/data was
 * missing from 2.5's). */
static const char *const Z88DK_KEEP_WINDOWS[] = {
    "bin/", "lib/", "include/", "libsrc/", "src/m4/", "src/appmake/data/", "LICENSE", NULL,
};

static const IDEToolDownload Z88DK_DOWNLOADS[] = {
    { RIDE51_TOOLS_URL("z88dk", "2.5-1"),
      "94e127bd6963eb8820548412be51fd4c86811f6c6412d7d807454b4953dd4965", 10969156u,
      IDE_TOOL_TAR_XZ, "", NULL },
    { "https://github.com/z88dk/z88dk/releases/download/v2.5/z88dk-win32-2.5.zip",
      "7f3a1618d6abb0ae8933833f5db88712c56d3caac85474b14fdc152296a045a7", 131062356u,
      IDE_TOOL_ZIP, "z88dk", Z88DK_KEEP_WINDOWS },
};

static const IDEToolHost Z88DK_HOSTS[] = {
    { "linux-x64", "bin", &Z88DK_DOWNLOADS[0] },
    { "windows-x64", "bin", &Z88DK_DOWNLOADS[1] },
};

/* zcc runs the rest of z88dk's programs through PATH and finds its
 * targets' configuration through ZCCCFG. */
static const char *const Z88DK_ENVIRONMENT[] = {
    "ZCCCFG=${root}/lib/config",
    "PATH=${bin}${pathsep}${env:PATH}",
    NULL,
};

/* DJGPP: GCC 12.2 and binutils for 32-bit DOS programs (build-djgpp 3.4).
 * Our Linux build is static (scripts/ride51-tools/djgpp.sh); its authors'
 * Windows build is the "standalone" one (its DLLs beside the programs),
 * all of it under djgpp/. GCC finds its parts from where it runs. */
static const char *const DJGPP_KEEP_WINDOWS[] = {
    "bin/", "lib/", "libexec/", "i586-pc-msdosdjgpp/", NULL,
};

static const IDEToolDownload DJGPP_DOWNLOADS[] = {
    { RIDE51_TOOLS_URL("djgpp", "12.2.0"),
      "a80171c1c2b433a454b49fbe195f42125a975f5d9f7a8473c4a5a7a59aafa680", 26622944u,
      IDE_TOOL_TAR_XZ, "", NULL },
    { "https://github.com/andrewwutw/build-djgpp/releases/download/v3.4/"
      "djgpp-mingw-gcc1220-standalone.zip",
      "6f88b531d216f4d92668c960b5cde9a829b5611e06d2c3e431041e33f01c1a52", 126821837u,
      IDE_TOOL_ZIP, "djgpp", DJGPP_KEEP_WINDOWS },
};

static const IDEToolHost DJGPP_HOSTS[] = {
    { "linux-x64", "bin", &DJGPP_DOWNLOADS[0] },
    { "windows-x64", "bin", &DJGPP_DOWNLOADS[1] },
};

static const char *const DJGPP_ENVIRONMENT[] = {
    "PATH=${bin}${pathsep}${env:PATH}",
    NULL,
};

/* The libraries (D-065): DOS code built by us with our DJGPP and with Open
 * Watcom (scripts/ride51-tools: allegro.sh, jgmod.sh, mikmod.sh), each with
 * its debugging build; one archive for every host, its libraries in lib/
 * (DJGPP's lib<name>.a, Open Watcom's <name>.lib). Packed again as -1 when
 * Open Watcom's builds were added (an archive published is never
 * replaced). */
#define RIDE51_TOOLS_DOS_URL(tool, version) \
    "https://github.com/area51bis/ride51-tools/raw/main/" tool "-" version "-dos.tar.xz"

static const IDEToolDownload LIBRARY_DOWNLOADS[] = {
    { RIDE51_TOOLS_DOS_URL("allegro", "4.2.2-1"),
      "9dc8d68cf932d17c3c29016823a3af5bd9f23eb445e886c63223a5f23f8bcdd6", 2399652u,
      IDE_TOOL_TAR_XZ, "", NULL },
    { RIDE51_TOOLS_DOS_URL("jgmod", "0.99-1"),
      "d005b9afc85ae326fede59a4e8c65ee2c4671e5d2b16083751293d40e3694ec6", 191612u,
      IDE_TOOL_TAR_XZ, "", NULL },
    { RIDE51_TOOLS_DOS_URL("mikmod", "3.3.13-1"),
      "8c37b6f481589cec8088ac09b28e8a7709629d963a2d2438838cc9921dac80f1", 1037144u,
      IDE_TOOL_TAR_XZ, "", NULL },
};

#define LIBRARY_HOSTS(name, download)                           \
    static const IDEToolHost name[] = {                         \
        { "linux-x64", "lib", &LIBRARY_DOWNLOADS[download] },   \
        { "linux-arm64", "lib", &LIBRARY_DOWNLOADS[download] }, \
        { "windows-x64", "lib", &LIBRARY_DOWNLOADS[download] }, \
    }
LIBRARY_HOSTS(ALLEGRO_HOSTS, 0);
LIBRARY_HOSTS(JGMOD_HOSTS, 1);
LIBRARY_HOSTS(MIKMOD_HOSTS, 2);

/* z51c: RIDE51's own compiler, beside the IDE's program on every host. */
static const IDEToolHost Z51_HOSTS[] = {
    { "linux-x64", "", NULL },
    { "linux-arm64", "", NULL },
    { "windows-x64", "", NULL },
};

static const IDEToolInfo TOOLS[] = {
    { "openwatcom", "Open Watcom C/C++", "msdos", "wcl", "WATCOM", WATCOM_HOSTS,
      (int)CORE_ARRAY_COUNT(WATCOM_HOSTS), WATCOM_ENVIRONMENT,
      "2.0 (2026-11-01 build, with DOS/4GW and PMODE/W)",
      "C and C++ compilers, assembler (wasm), linker and the DOS/4GW and PMODE/W extenders, "
      "for 16 and 32-bit DOS",
      "Sybase Open Watcom Public License 1.0",
      "https://github.com/open-watcom/open-watcom-v2/blob/master/license.txt",
      "https://github.com/open-watcom/open-watcom-v2", false, false },
    { "nasm", "NASM", "msdos", "nasm", NULL, NASM_HOSTS, (int)CORE_ARRAY_COUNT(NASM_HOSTS),
      NULL, "3.02",
      "x86 assembler: DOS programs on their own, or OMF objects for Open Watcom's linker",
      "BSD 2-Clause", "https://github.com/netwide-assembler/nasm/blob/master/LICENSE",
      "https://www.nasm.us", false, false },
    { "djgpp", "DJGPP", "msdos", "i586-pc-msdosdjgpp-gcc", NULL, DJGPP_HOSTS,
      (int)CORE_ARRAY_COUNT(DJGPP_HOSTS), DJGPP_ENVIRONMENT, "GCC 12.2.0 (build-djgpp 3.4)",
      "C and C++ compilers (GCC), assembler and linker for 32-bit DOS programs, which run "
      "on a DPMI host (dos51's own, or CWSDPMI on a real PC)",
      "GPL 3 (GCC, binutils), DJGPP's (its C library)",
      "https://www.delorie.com/djgpp/dl/ofc/simtel/v2/copying.dj",
      "https://www.delorie.com/djgpp/", false, false },
    { "allegro", "Allegro", "msdos", "liballeg.a", NULL, ALLEGRO_HOSTS,
      (int)CORE_ARRAY_COUNT(ALLEGRO_HOSTS), NULL, "4.2.2 (allegro-4.2.2-xc; DJGPP and Open Watcom)",
      "Game programming library for 32-bit DOS programs: graphics (VGA, mode-X, VESA), sound "
      "(Sound Blaster, AdLib, MIDI), keyboard, mouse, joystick, timers, datafiles",
      "Giftware", "https://liballeg.org/license.html", "https://liballeg.org", false, true },
    { "jgmod", "JGMOD", "msdos", "libjgmod.a", NULL, JGMOD_HOSTS,
      (int)CORE_ARRAY_COUNT(JGMOD_HOSTS), NULL, "0.99 (for Allegro 4; DJGPP and Open Watcom)",
      "Module music for Allegro's programs: MOD, S3M, XM, IT and UMX through Allegro's sound",
      "JGMOD's (guestware: free to use, change and give away)",
      "https://github.com/ArtificialRaccoon/JGMOD/blob/main/readme.txt",
      "https://github.com/ArtificialRaccoon/JGMOD", false, true },
    { "mikmod", "MikMod", "msdos", "libmikmod.a", NULL, MIKMOD_HOSTS,
      (int)CORE_ARRAY_COUNT(MIKMOD_HOSTS), NULL,
      "3.3.13 (libmikmod's DOS port; DJGPP and Open Watcom)",
      "Module music and sound effects on their own: MOD, S3M, XM, IT and more, through "
      "Sound Blaster, Gravis Ultrasound or Windows Sound System",
      "LGPL 2 or later",
      "https://sourceforge.net/p/mikmod/code/ci/master/tree/libmikmod/COPYING.LIB",
      "https://mikmod.sourceforge.net", false, true },
    { "sjasmplus", "SjASMPlus", "zxspectrum;amstradcpc", "sjasmplus", NULL, SJASMPLUS_HOSTS,
      (int)CORE_ARRAY_COUNT(SJASMPLUS_HOSTS), NULL, "1.24.0",
      "Z80 assembler that builds a whole Spectrum or CPC program (TAP, SNA, CDT) from one file",
      "BSD 3-Clause", "https://github.com/z00m128/sjasmplus/blob/master/LICENSE.md",
      "https://github.com/z00m128/sjasmplus", false, false },
    { "z88dk", "z88dk", "zxspectrum;amstradcpc", "zcc", NULL, Z88DK_HOSTS,
      (int)CORE_ARRAY_COUNT(Z88DK_HOSTS),
      Z88DK_ENVIRONMENT, "2.5",
      "Z80 C compiler (sccz80), assembler, linker and libraries, for the Spectrum, the CPC and "
      "more",
      "Clarified Artistic License", "https://github.com/z88dk/z88dk/blob/master/LICENSE",
      "https://z88dk.org", false, false },
    { "z51", "Z51", "zxspectrum;amstradcpc", "z51c", NULL, Z51_HOSTS,
      (int)CORE_ARRAY_COUNT(Z51_HOSTS), NULL, "RIDE51's own",
      "The Z51 language's compiler and assembler, for the Spectrum and the CPC (14)",
      "RIDE51's", "", "", true, false },
};

static const char *const SOURCE_NAMES[IDE_TOOL_SOURCE_COUNT] = {
    "configured", "installed by RIDE51", "installed on the system", "comes with RIDE51",
};

int IDETools::count()
{
    return (int)CORE_ARRAY_COUNT(TOOLS);
}

const IDEToolInfo &IDETools::at(int index)
{
    CORE_ASSERT(index >= 0 && index < count());
    return TOOLS[index];
}

const IDEToolInfo *IDETools::find(const char *id)
{
    int i;
    for (i = 0; i < count(); i++) {
        if (strcmp(TOOLS[i].id, id) == 0) {
            return &TOOLS[i];
        }
    }
    return NULL;
}

bool IDETools::buildsFor(const IDEToolInfo &tool, const char *platform)
{
    return IDEToolchains::inList(tool.platforms, platform);
}

const char *IDETools::sourceName(IDEToolSource source)
{
    return SOURCE_NAMES[source];
}

const IDEToolHost *IDETools::host(const IDEToolInfo &tool)
{
    int i;
    for (i = 0; i < tool.hostCount; i++) {
        if (strcmp(tool.hosts[i].host, CORE_HOST_ID) == 0) {
            return &tool.hosts[i];
        }
    }
    return NULL;
}

const char *IDETools::suffix(const IDEToolInfo &tool)
{
    return tool.library ? "" : CORE_HOST_EXE_SUFFIX;
}

/* The directory of the tool's programs on this host, or NULL. */
static const char *hostBin(const IDEToolInfo &tool)
{
    const IDEToolHost *host = IDETools::host(tool);
    return host ? host->bin : NULL;
}

static bool isFile(const char *path)
{
    PlatFileInfo info;
    return plat_file_info(path, &info, NULL) == CORE_STATUS_OK && !info.is_dir;
}

/* ---- Configuration ------------------------------------------------------ */

IDETools::IDETools(const char *configFile, const char *installDir)
    : _configFile(configFile), _installDir(installDir), _configured(new UIString[count()])
{
}

IDETools::~IDETools()
{
    delete[] _configured;
}

bool IDETools::load(CoreError *err)
{
    AppConfigSpec        spec;
    CoreArena            arena;
    CoreError            why;
    const CoreJsonValue *root = NULL, *tools;
    bool                 ok = true;
    int                  i;

    memset(&spec, 0, sizeof spec);
    spec.path = _configFile.cStr();
    spec.current_format = 1;
    core_arena_init(&arena, 0);
    core_error_clear(&why);
    for (i = 0; i < count(); i++) {
        _configured[i].set("");
    }
    _loadProblem.set("");
    switch (app_config_load(&spec, &arena, &root, &why)) {
    case APP_CONFIG_LOADED:
        break;
    case APP_CONFIG_DEFAULTS:
        core_arena_fini(&arena);
        return true;
    case APP_CONFIG_RECOVERED:
    case APP_CONFIG_NEWER:
    case APP_CONFIG_INVALID:
        _loadProblem.set(why.message);
        if (err) {
            *err = why;
        }
        core_arena_fini(&arena);
        return false;
    }
    tools = core_json_object_get(root, "tools");
    for (i = 0; i < count() && tools && tools->type == CORE_JSON_OBJECT; i++) {
        const CoreJsonValue *tool = core_json_object_get(tools, TOOLS[i].id);
        const CoreJsonValue *path = tool ? core_json_object_get(tool, "path") : NULL;
        if (path && path->type == CORE_JSON_STRING) {
            _configured[i].set(path->as.string.ptr, path->as.string.len);
        } else if (tool) {
            core_error_set(&why, CORE_STATUS_PARSE_ERROR,
                           "%s: tools.%s needs a \"path\" string (line %u)", spec.path,
                           TOOLS[i].id, (unsigned)tool->line);
            _loadProblem.set(why.message);
            ok = false;
        }
    }
    if (!ok && err) {
        *err = why;
    }
    core_arena_fini(&arena);
    return ok;
}

const char *IDETools::configuredPath(const char *id) const
{
    const IDEToolInfo *tool = find(id);
    return tool ? _configured[tool - TOOLS].cStr() : "";
}

bool IDETools::setConfiguredPath(const char *id, const char *path, CoreError *err)
{
    const IDEToolInfo *tool = find(id);
    CoreStrBuf         text, dir;
    CoreJsonWriter     w;
    bool               ok;
    int                i;

    if (!tool) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "no tool %s", id);
        return false;
    }
    _configured[tool - TOOLS].set(path);
    core_strbuf_init(&text);
    core_strbuf_init(&dir);
    core_json_writer_init(&w, &text, 1);
    core_json_write_begin_object(&w);
    core_json_write_key(&w, CORE_STR_LIT("format"));
    core_json_write_integer(&w, 1);
    core_json_write_key(&w, CORE_STR_LIT("tools"));
    core_json_write_begin_object(&w);
    for (i = 0; i < count(); i++) {
        if (_configured[i].cStr()[0]) {
            core_json_write_key(&w, core_str_from_cstr(TOOLS[i].id));
            core_json_write_begin_object(&w);
            core_json_write_key(&w, CORE_STR_LIT("path"));
            core_json_write_string(&w, core_str_from_cstr(_configured[i].cStr()));
            core_json_write_end_object(&w);
        }
    }
    core_json_write_end_object(&w);
    core_json_write_end_object(&w);
    core_strbuf_append_char(&text, '\n');
    core_strbuf_append_str(&dir, core_path_parent(core_str_from_cstr(_configFile.cStr())));
    ok = plat_dir_create_all(core_strbuf_cstr(&dir), err) == CORE_STATUS_OK &&
         plat_file_write_atomic(_configFile.cStr(), text.data, text.len, err) == CORE_STATUS_OK;
    core_strbuf_fini(&text);
    core_strbuf_fini(&dir);
    return ok;
}

bool IDETools::rootHolds(const IDEToolInfo &tool, const char *root) const
{
    IDEToolLocation unused;
    return holds(tool, root, &unused);
}

/* ---- Locating ----------------------------------------------------------- */

/* Whether `root` holds the tool on this host; fills `out` if so. */
bool IDETools::holds(const IDEToolInfo &tool, const char *root, IDEToolLocation *out) const
{
    const char *bin = hostBin(tool);
    CoreStrBuf  dir, program;
    bool        found;

    if (!bin || !root[0]) {
        return false;
    }
    core_strbuf_init(&dir);
    core_strbuf_init(&program);
    core_strbuf_append_cstr(&dir, root);
    core_path_append(&dir, core_str_from_cstr(bin));
    core_strbuf_append_str(&program, core_strbuf_view(&dir));
    core_path_append(&program, core_str_from_cstr(tool.program));
    core_strbuf_append_cstr(&program, suffix(tool));
    found = isFile(core_strbuf_cstr(&program));
    if (found) {
        out->tool = &tool;
        out->root.set(root);
        out->bin.set(core_strbuf_cstr(&dir));
    }
    core_strbuf_fini(&dir);
    core_strbuf_fini(&program);
    return found;
}

bool IDETools::fromVariable(const IDEToolInfo &tool, IDEToolLocation *out) const
{
    CoreStrBuf value;
    bool       found;

    if (!tool.rootVariable) {
        return false;
    }
    core_strbuf_init(&value);
    found = variable(tool.rootVariable, &value) && holds(tool, core_strbuf_cstr(&value), out);
    core_strbuf_fini(&value);
    return found;
}

/* The first directory of PATH with the tool's program; its root is the
 * directory above. */
bool IDETools::fromPath(const IDEToolInfo &tool, IDEToolLocation *out) const
{
    CoreStrBuf  path, program;
    const char *start;
    bool        found = false;

    if (tool.library) {
        return false;   /* no programs */
    }
    core_strbuf_init(&path);
    core_strbuf_init(&program);
    variable("PATH", &path);
    for (start = core_strbuf_cstr(&path); *start && !found;) {
        const char *end = strchr(start, CORE_PATH_LIST_SEPARATOR);
        size_t      len = end ? (size_t)(end - start) : strlen(start);
        CoreStr     dir = core_str_make(start, len);
        core_strbuf_clear(&program);
        core_strbuf_append_str(&program, dir);
        core_path_append(&program, core_str_from_cstr(tool.program));
        core_strbuf_append_cstr(&program, CORE_HOST_EXE_SUFFIX);
        if (len > 0 && core_path_is_absolute(dir) && isFile(core_strbuf_cstr(&program))) {
            UIString root(core_path_parent(dir).ptr, core_path_parent(dir).len);
            out->tool = &tool;
            out->root = root;
            out->bin.set(dir.ptr, dir.len);
            found = true;
        }
        start = end ? end + 1 : start + len;
    }
    core_strbuf_fini(&path);
    core_strbuf_fini(&program);
    return found;
}

bool IDETools::locate(const IDEToolInfo &tool, IDEToolLocation *out, CoreError *err) const
{
    const char *configured = configuredPath(tool.id);
    CoreStrBuf  installed;
    bool        found;

    if (!hostBin(tool)) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "%s has no programs for %s", tool.name,
                       CORE_HOST_ID);
        return false;
    }
    if (tool.bundled) { /* beside the IDE's program */
        CoreStrBuf dir;
        core_strbuf_init(&dir);
        plat_program_path(&dir, NULL);
        core_strbuf_truncate(&dir, core_path_parent(core_strbuf_view(&dir)).len);
        out->source = IDE_TOOL_BUNDLED;
        found = holds(tool, core_strbuf_cstr(&dir), out);
        if (!found) {
            core_error_set(err, CORE_STATUS_NOT_FOUND, "%s%s is not beside RIDE51's program in %s",
                           tool.program, suffix(tool), core_strbuf_cstr(&dir));
        }
        core_strbuf_fini(&dir);
        return found;
    }
    if (configured[0]) {
        out->source = IDE_TOOL_CONFIGURED;
        if (holds(tool, configured, out)) {
            return true;
        }
        core_error_set(err, CORE_STATUS_NOT_FOUND,
                       "%s is configured at %s, but %s/%s%s is not there", tool.name,
                       configured, hostBin(tool), tool.program, suffix(tool));
        return false;
    }
    core_strbuf_init(&installed);
    core_strbuf_append_cstr(&installed, _installDir.cStr());
    core_path_append(&installed, core_str_from_cstr(tool.id));
    out->source = IDE_TOOL_INSTALLED;
    found = holds(tool, core_strbuf_cstr(&installed), out);
    if (!found) {
        out->source = IDE_TOOL_SYSTEM;
        found = fromVariable(tool, out) || fromPath(tool, out);
    }
    if (!found && tool.library) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s was not found: not configured, not in %s",
                       tool.name, core_strbuf_cstr(&installed));
    } else if (!found) {
        core_error_set(err, CORE_STATUS_NOT_FOUND,
                       "%s was not found: not configured, not in %s, and %s%s is not in PATH",
                       tool.name, core_strbuf_cstr(&installed), tool.program,
                       CORE_HOST_EXE_SUFFIX);
    }
    core_strbuf_fini(&installed);
    return found;
}

bool IDETools::installedVersion(const IDEToolInfo &tool, UIString *version) const
{
    CoreStrBuf      dir;
    IDEToolManifest manifest;
    bool            found;

    core_strbuf_init(&dir);
    core_strbuf_append_cstr(&dir, _installDir.cStr());
    core_path_append(&dir, core_str_from_cstr(tool.id));
    found = manifest.read(core_strbuf_cstr(&dir), NULL) == CORE_STATUS_OK &&
            strcmp(manifest.id.cStr(), tool.id) == 0;
    if (found) {
        *version = manifest.version;
    }
    core_strbuf_fini(&dir);
    return found;
}

/* ---- Environment -------------------------------------------------------- */

struct IDETools::EnvironmentLookup {
    const IDETools        *tools;
    const IDEToolLocation *location;
};

bool IDETools::variable(const char *name, CoreStrBuf *out) const
{
    return plat_env_get(name, out);
}

/* The variables of environment templates (see the header). */
bool IDETools::lookupVariable(CoreStr name, CoreStrBuf *out, void *user)
{
    const EnvironmentLookup *l = (const EnvironmentLookup *)user;
    static const CoreStr ENV = CORE_STR_LIT("env:");

    if (core_str_eq_cstr(name, "root")) {
        core_strbuf_append_cstr(out, l->location->root.cStr());
    } else if (core_str_eq_cstr(name, "bin")) {
        core_strbuf_append_cstr(out, l->location->bin.cStr());
    } else if (core_str_eq_cstr(name, "pathsep")) {
        core_strbuf_append_char(out, CORE_PATH_LIST_SEPARATOR);
    } else if (core_str_starts_with(name, ENV)) {
        UIString var(name.ptr + ENV.len, name.len - ENV.len);
        l->tools->variable(var.cStr(), out);   /* unset: empty */
    } else {
        return false;
    }
    return true;
}

bool IDETools::environment(const IDEToolLocation &location, UIStringList *out,
                           CoreError *err) const
{
    EnvironmentLookup l;
    CoreStrBuf        entry;
    const char *const *e;
    bool              ok = true;

    l.tools = this;
    l.location = &location;
    core_strbuf_init(&entry);
    for (e = location.tool->environment; e && *e && ok; e++) {
        core_strbuf_clear(&entry);
        ok = core_template_expand(core_str_from_cstr(*e), lookupVariable, &l, &entry, err) ==
             CORE_STATUS_OK;
        if (ok) {
            out->add(core_strbuf_cstr(&entry));
        }
    }
    core_strbuf_fini(&entry);
    return ok;
}
