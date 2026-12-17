#include "ide/debug/IDEEmulators.h"

#include "ide/config/IDESettings.h"
#include "ide/tools/IDEProcessRun.h"

#include "core/json.h"
#include "core/path.h"
#include "plat/fs.h"
#include "plat/process.h"

#include <string.h>

/* ---- The emulators ------------------------------------------------------------- */

static const char *const RIDE_DOS_RUN[] = { "--mount", "C=${dir}", "--drive", "C", "${file}",
                                            NULL };
static const char *const RIDE_DOS_DEBUG[] = { "--mount", "C=${dir}", "--drive", "C",
                                           "--debug-port", "0", "--debug-token", "${token}",
                                           "${file}", NULL };
/* the program's processor: a 486 DX for a 486's, older ones run on its 386 DX; or the one
 * the run chose */
static const IDEToolchainOption RIDE_DOS_SETTINGS[] = {
    { "cpu", "486", "--cpu 486", "dos.cpu=program" },
    { "dos.cpu", "386", "--cpu 386", NULL },
    { "dos.cpu", "486", "--cpu 486", NULL },
    { NULL, NULL, NULL, NULL },
};

/* The others: the program as their last argument. ride-zx: a snapshot starts at once (in the
 * model it is of); a tape is in the player and loads as the model's ROM loads one
 * (--auto-load: LOAD "" on the 48K); a disk is in drive A and boots (TR-DOS runs its
 * "boot", the +3's Loader loads its DISK); a ZX81's or a ZX80's program (.p, .o) loads as
 * its ROM's LOAD loads it, a ZX80's RUN typed as it ends. ride-cpc: a tape's or a disk's
 * program starts at once (binary code put in memory as RUN" leaves it, another loaded by
 * RUN"). ride-msx: a cartridge is in slot 1 as the machine starts, debugged from its INIT
 * (the BIOS started); a tape's binary program starts at once. ride-sms and ride-nes: the
 * cartridge in its slot as the machine starts (ride-sms without a BIOS). ride-c64: a program
 * (.prg) loaded once the KERNAL waits for a key, RUN typed (a BASIC line's SYS starts
 * machine code). ride-atari: a program (.xex) loaded as the OS boots, BASIC off, and run.
 * ride-snes, ride-md and ride-gb: the cartridge in its slot as the machine starts (ride-gb
 * without a boot ROM: at 0100h). */
static const char *const RUN[] = { "${file}", NULL };
static const char *const DEBUG[] = { "--debug-port", "0", "--debug-token", "${token}",
                                     "${file}", NULL };
static const char *const AUTO_LOAD[] = { "--auto-load", NULL };

static const IDEEmulator EMULATORS[] = {
    { "msdos", "ride-dos", "dos", NULL, NULL, RIDE_DOS_RUN, RIDE_DOS_DEBUG, NULL, NULL,
      RIDE_DOS_SETTINGS },
    /* ride-zx is also the ZX81 and the ZX80 (D-146) */
    { "zxspectrum", "ride-zx", "zx", "spectrum", "zx.machine", RUN, DEBUG,
      "tap;tzx;trd;scl;dsk", AUTO_LOAD, NULL },
    { "zx81", "ride-zx", "zx81", "zx81", "zx81.machine", RUN, DEBUG, "p;81", AUTO_LOAD, NULL },
    { "zx80", "ride-zx", "zx80", "zx80", "zx80.machine", RUN, DEBUG, "o;80", AUTO_LOAD, NULL },
    { "amstradcpc", "ride-cpc", "cpc", NULL, "cpc.machine", RUN, DEBUG, "cdt;tzx;dsk", AUTO_LOAD,
      NULL },
    { "msx", "ride-msx", "msx", NULL, "msx.machine", RUN, DEBUG, "cas;tsx;dsk", AUTO_LOAD, NULL },
    /* ride-sms is also the Game Gear (D-118), the SG-1000 and SC-3000 (D-124) and the
     * ColecoVision (D-128) */
    { "sms", "ride-sms", "sms", "sms", "sms.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "gg", "ride-sms", "gg", "gg", "gg.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "sg1000", "ride-sms", "sg1000", "sg1000", "sg1000.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "coleco", "ride-sms", "coleco", "coleco", "coleco.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "nes", "ride-nes", "nes", NULL, "nes.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "c64", "ride-c64", "c64", NULL, "c64.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "atari", "ride-atari", "atari", NULL, "atari.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "snes", "ride-snes", "snes", NULL, "snes.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "megadrive", "ride-md", "md", NULL, "md.machine", RUN, DEBUG, NULL, NULL, NULL },
    { "gb", "ride-gb", "gb", NULL, "gb.machine", RUN, DEBUG, NULL, NULL, NULL },
};

const IDEEmulator *IDEEmulators::of(const char *platform)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(EMULATORS); i++) {
        if (strcmp(EMULATORS[i].platform, platform) == 0) {
            return &EMULATORS[i];
        }
    }
    return NULL;
}

bool IDEEmulators::loads(const IDEEmulator &emulator, const char *program)
{
    CoreStr     ext = core_path_extension(core_str_from_cstr(program));
    const char *p = emulator.loaded;
    while (p != NULL && *p) {
        size_t n = strcspn(p, ";");
        if (ext.len == n && core_str_eq_nocase(ext, core_str_make(p, n))) {
            return true;
        }
        p += n + (p[n] == ';');
    }
    return false;
}

/* ---- The descriptions ---------------------------------------------------------- */

static IDEEmulators *g_instance = NULL;   /* the process' (see the header) */
static IDEEmulators *g_loaded = NULL;     /* the one read from the IDE's directory */

IDEEmulators::IDEEmulators()
{
    core_arena_init(&_arena, 0);
    core_array_init(&_settings, sizeof(IDESettingInfo *));
    core_array_init(&_options, sizeof(const char *));
}

IDEEmulators::~IDEEmulators()
{
    if (g_instance == this) {
        g_instance = NULL;
    }
    core_array_fini(&_settings);
    core_array_fini(&_options);
    core_arena_fini(&_arena);
}

const IDESettingInfo &IDEEmulators::setting(int index) const
{
    return **CORE_ARRAY_AT(&_settings, IDESettingInfo *, (size_t)index);
}

static void collect(PlatProcessStream stream, const char *data, size_t len, void *user)
{
    if (stream == PLAT_PROCESS_STDOUT) {
        core_strbuf_append((CoreStrBuf *)user, data, len);
    }
}

bool IDEEmulators::describe(const char *dir, const char *program, CoreStrBuf *out)
{
    static const uint64_t PUMP_NS = 100000000u, LIMIT = 50;   /* 5 s at most */
    CoreStrBuf      exe;
    PlatProcessDesc desc;
    PlatProcess    *p;
    uint64_t        waited = 0;
    bool            ok;
    core_strbuf_init(&exe);
    if (dir != NULL) {
        core_strbuf_append_cstr(&exe, dir);
    } else {
        plat_program_path(&exe, NULL);
        core_strbuf_truncate(&exe, core_path_parent(core_strbuf_view(&exe)).len);
    }
    core_path_append(&exe, core_str_from_cstr(program));
    core_strbuf_append_cstr(&exe, CORE_HOST_EXE_SUFFIX);
    const char *argv[] = { core_strbuf_cstr(&exe), "--describe", NULL };
    memset(&desc, 0, sizeof desc);
    desc.argv = argv;
    p = plat_process_spawn(&desc, NULL);
    if (p != NULL) {
        while (!plat_process_pump(p, PUMP_NS, collect, out)) {
            if (++waited == LIMIT) {
                plat_process_kill(p);
            }
        }
    }
    ok = p != NULL && plat_process_exit_code(p) == 0;
    plat_process_destroy(p);
    core_strbuf_fini(&exe);
    return ok;
}

void IDEEmulators::load(const char *dir)
{
    CoreStrBuf output;
    size_t     i, k;
    core_strbuf_init(&output);
    for (i = 0; i < CORE_ARRAY_COUNT(EMULATORS); i++) {
        const char *program = EMULATORS[i].program;
        bool        asked = false;
        UIString    why;
        for (k = 0; k < i; k++) {
            asked = asked || strcmp(EMULATORS[k].program, program) == 0;
        }
        core_strbuf_clear(&output);
        if (asked || !describe(dir, program, &output)) {
            continue;   /* not there: no settings */
        }
        if (!take(program, output.data, output.len, &why)) {
            core_strbuf_clear(&output);
            core_strbuf_append_fmt(&output, "%s: %s", program, why.cStr());
            _problems.add(output.data);
        }
    }
    core_strbuf_fini(&output);
}

static const char *text(const CoreJsonValue *o, const char *key)
{
    const CoreJsonValue *v = o != NULL ? core_json_object_get(o, key) : NULL;
    return v != NULL && v->type == CORE_JSON_STRING ? v->as.string.ptr : NULL;
}

static bool flag(const CoreJsonValue *o, const char *key)
{
    const CoreJsonValue *v = core_json_object_get(o, key);
    return v != NULL && v->type == CORE_JSON_BOOL && v->as.boolean;
}

/* Whether `system` is NULL or in the list `systems` (NULL: every one). */
static bool ofSystem(const CoreJsonValue *systems, const char *system)
{
    size_t i;
    if (system == NULL || systems == NULL || systems->type != CORE_JSON_ARRAY) {
        return true;
    }
    for (i = 0; i < systems->as.array.count; i++) {
        const CoreJsonValue *s = systems->as.array.items[i];
        if (s->type == CORE_JSON_STRING && strcmp(s->as.string.ptr, system) == 0) {
            return true;
        }
    }
    return false;
}

/* `label` without its menus' '&' ("&Late timings": "Late timings"). */
static const char *plain(CoreArena *arena, const char *label)
{
    size_t n = strlen(label), i, k = 0;
    char  *out = (char *)core_arena_alloc_aligned(arena, 1 + n, 1);
    for (i = 0; i < n; i++) {
        if (label[i] != '&' || label[i + 1] == '&') {
            out[k++] = label[i];
            i += label[i] == '&';
        }
    }
    out[k] = '\0';
    return out;
}

/* `prefix`.`id`, the id's words in camel case ("zx", "late-timings": "zx.lateTimings"). */
static const char *keyOf(CoreArena *arena, const char *prefix, const char *id)
{
    size_t n = strlen(prefix), m = strlen(id), k = n + 1, i;
    char  *out = (char *)core_arena_alloc_aligned(arena, 1 + n + 1 + m, 1);
    memcpy(out, prefix, n);
    out[n] = '.';
    for (i = 0; i < m; i++) {
        if (id[i] == '-' && id[i + 1] >= 'a' && id[i + 1] <= 'z') {
            out[k++] = (char)(id[++i] - 'a' + 'A');
        } else {
            out[k++] = id[i];
        }
    }
    out[k] = '\0';
    return out;
}

bool IDEEmulators::take(const char *program, const char *json, size_t len, UIString *why)
{
    CoreError            err;
    const CoreJsonValue *root, *list;
    size_t               e, i, k, n;

    core_error_clear(&err);
    root = json != NULL ? core_json_parse(&_arena, json, len, NULL, &err) : NULL;
    list = root != NULL && root->type == CORE_JSON_OBJECT
               ? core_json_object_get(root, "settings") : NULL;
    if (list == NULL || list->type != CORE_JSON_ARRAY) {
        why->set(root == NULL && err.message[0] ? err.message : "no \"settings\"");
        return false;
    }
    for (e = 0; e < CORE_ARRAY_COUNT(EMULATORS); e++) {
        const IDEEmulator &emulator = EMULATORS[e];
        if (strcmp(emulator.program, program) != 0) {
            continue;
        }
        for (i = 0; i < list->as.array.count; i++) {
            const CoreJsonValue *s = list->as.array.items[i];
            const CoreJsonValue *values = core_json_object_get(s, "values");
            const CoreJsonValue *def = core_json_object_get(s, "ideDefault");
            const char          *id = text(s, "id"), *label = text(s, "label");
            IDESettingInfo      *info;
            IDESettingValue     *v = NULL;
            CoreStrBuf           defJson;
            if (id == NULL || label == NULL) {
                why->set("a setting without its id or label");
                return false;
            }
            if (!flag(s, "option") || !flag(s, "ide") ||
                !ofSystem(core_json_object_get(s, "systems"), emulator.system)) {
                continue;
            }
            def = def != NULL ? def : core_json_object_get(s, "default");
            if (values != NULL && values->type == CORE_JSON_ARRAY) {
                n = values->as.array.count;
                v = CORE_ARENA_NEW_ARRAY(&_arena, IDESettingValue, n + 1);
                for (k = 0, n = 0; k < values->as.array.count; k++) {
                    const CoreJsonValue *value = values->as.array.items[k];
                    const char          *system = text(value, "system");
                    if (text(value, "id") == NULL || text(value, "label") == NULL) {
                        why->set("a value without its id or label");
                        return false;
                    }
                    if (system == NULL || emulator.system == NULL ||
                        strcmp(system, emulator.system) == 0) {
                        v[n].value = text(value, "id");
                        v[n++].label = plain(&_arena, text(value, "label"));
                    }
                }
                v[n].value = NULL;
                v[n].label = NULL;
            }
            if (def == NULL || def->type != (v != NULL ? CORE_JSON_STRING : CORE_JSON_BOOL)) {
                CoreStrBuf message;
                core_strbuf_init(&message);
                core_strbuf_append_fmt(&message, "%s: its default is not one of its values", id);
                why->set(message.data);
                core_strbuf_fini(&message);
                return false;
            }
            info = CORE_ARENA_NEW(&_arena, IDESettingInfo);
            info->key = keyOf(&_arena, emulator.prefix, id);
            info->type = v != NULL ? IDE_SETTING_CHOICE : IDE_SETTING_BOOL;
            core_strbuf_init(&defJson);
            {
                CoreJsonWriter w;
                core_json_writer_init(&w, &defJson, 0);
                core_json_write_value(&w, def);
            }
            info->defaultJson = core_arena_strndup(&_arena, defJson.data, defJson.len);
            core_strbuf_fini(&defJson);
            info->category = IDE_CATEGORY_RUN;
            info->platform = emulator.platform;
            info->label = plain(&_arena, label);
            info->description = text(s, "help") != NULL ? text(s, "help") : "";
            info->choices = v != NULL ? IDE_CHOICES_FIXED : IDE_CHOICES_NONE;
            info->values = v;
            info->minimum = 0;
            info->maximum = 0;
            core_array_append(&_settings, &info);
            core_array_append(&_options, &id);
        }
    }
    return true;
}

void IDEEmulators::arguments(const IDEResolvedConfig &config, UIStringList *out) const
{
    const IDEEmulator        *emulator = of(config.platform());
    const IDEToolchainOption *row;
    int                       i;
    if (emulator == NULL) {
        return;
    }
    if (emulator->machine != NULL && config.value(emulator->machine) != NULL) {
        out->add("--machine");
        out->add(config.string(emulator->machine));
    }
    for (row = emulator->settings; row != NULL && row->setting; row++) {
        if (IDEToolchains::applies(*row, config)) {
            UIStringList words;
            IDEProcessRun::splitArguments(row->arguments, &words);
            for (i = 0; i < words.count(); i++) {
                out->add(words.at(i).cStr());
            }
        }
    }
    for (i = 0; i < settingCount(); i++) {
        const IDESettingInfo &info = setting(i);
        const CoreJsonValue  *value = config.value(info.key);
        CoreStrBuf            option;
        if (!IDESettingsSchema::appliesTo(info, emulator->platform) || value == NULL) {
            continue;
        }
        core_strbuf_init(&option);
        core_strbuf_append_fmt(&option, "--%s", *CORE_ARRAY_AT(&_options, const char *,
                                                                (size_t)i));
        if (value->type == CORE_JSON_STRING) {
            out->add(option.data);
            out->add(value->as.string.ptr);
        } else if (value->type == CORE_JSON_BOOL && value->as.boolean) {
            out->add(option.data);
        }
        core_strbuf_fini(&option);
    }
}

/* ---- The instance -------------------------------------------------------------- */

const IDEEmulators &IDEEmulators::instance()
{
    if (g_instance == NULL) {
        if (g_loaded == NULL) {
            g_loaded = new IDEEmulators();   /* kept while the process runs */
            g_loaded->load(NULL);
        }
        g_instance = g_loaded;
    }
    return *g_instance;
}

void IDEEmulators::setInstance(IDEEmulators *emulators)
{
    g_instance = emulators;
}
