#include "ide/build/IDEToolIncludes.h"

#include "core/alloc.h"
#include "core/path.h"
#include "plat/fs.h"
#include "plat/process.h"

#include <string.h>

typedef void (*WayFn)(IDEToolIncludes *self, const IDEPlannedStep &step, const char *way,
                      const char *file, UIStringList *out);

/* `text` put after `s`'s. */
static void append(UIString *s, const char *text)
{
    CoreStrBuf b;
    core_strbuf_init(&b);
    core_strbuf_append_cstr(&b, s->cStr());
    core_strbuf_append_cstr(&b, text);
    s->set(core_strbuf_cstr(&b));
    core_strbuf_fini(&b);
}

/* `dir` normalized, added to `out` when not there (and not "."). */
static void addDir(const char *dir, size_t len, UIStringList *out)
{
    CoreStrBuf path;
    if (len == 0 || (len == 1 && dir[0] == '.')) {
        return;
    }
    core_strbuf_init(&path);
    core_strbuf_append(&path, dir, len);
    core_path_normalize(&path);
    if (out->find(core_strbuf_cstr(&path)) < 0) {
        out->add(core_strbuf_cstr(&path));
    }
    core_strbuf_fini(&path);
}

/* The value of `name` in the step's environment ("NAME=value"), or NULL. */
static const char *environmentValue(const IDEPlannedStep &step, const char *name)
{
    size_t n = strlen(name);
    for (int i = step.environment.count() - 1; i >= 0; i--) {   /* the last one counts */
        const char *e = step.environment.at(i).cStr();
        if (strncmp(e, name, n) == 0 && e[n] == '=') {
            return e + n + 1;
        }
    }
    return NULL;
}

/* ---- env:NAME ------------------------------------------------------------------- */

static void fromEnvironment(IDEToolIncludes *self, const IDEPlannedStep &step, const char *way,
                            const char *file, UIStringList *out)
{
    const char *value = environmentValue(step, way + strlen("env:"));
    CORE_UNUSED(self);
    CORE_UNUSED(file);
    while (value != NULL && *value) {
        const char *end = strchr(value, CORE_PATH_LIST_SEPARATOR);
        size_t      len = end ? (size_t)(end - value) : strlen(value);
        addDir(value, len, out);
        value = end ? end + 1 : NULL;
    }
}

/* ---- z88dk-config --------------------------------------------------------------- */

/* A target's configuration as zcc reads it: OPTIONS, and each CLIB's and SUBTYPE's words by
 * name. */
struct ZccConfig {
    UIString     options;
    UIStringList clibs, subtypes;   /* "name words..." */
};

/* The words of `text`, split at blanks outside double quotes (kept), into `out`. */
static void zccWords(const char *text, UIStringList *out)
{
    while (*text) {
        while (*text == ' ' || *text == '\t') {
            text++;
        }
        const char *start = text;
        bool        quoted = false;
        while (*text && (quoted || (*text != ' ' && *text != '\t'))) {
            quoted = *text == '"' ? !quoted : quoted;
            text++;
        }
        if (text > start) {
            UIString word;
            word.set(start, (size_t)(text - start));
            out->add(word.cStr());
        }
    }
}

/* Reads `name` of folder `dir` into `config`, following its INCLUDEs (depth: a loop's end). */
static void zccRead(const char *dir, const char *name, ZccConfig *config, int depth)
{
    CoreStrBuf path;
    char      *data = NULL;
    size_t     size;
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, dir);
    core_path_append(&path, core_str_from_cstr(name));
    if (depth < 4 && plat_file_read_all(core_strbuf_cstr(&path), &data, &size, NULL) ==
                         CORE_STATUS_OK) {
        for (char *line = data; line && *line;) {
            char *end = strchr(line, '\n');
            if (end) {
                *end = 0;
            }
            for (char *c = line; *c; c++) {   /* CR LF files; tabs as blanks */
                *c = *c == '\r' || *c == '\t' ? ' ' : *c;
            }
            char *key = line, *rest = line;
            while (*rest && *rest != ' ') {
                rest++;
            }
            if (*rest) {
                *rest++ = 0;
            }
            while (*rest == ' ') {
                rest++;
            }
            for (size_t n = strlen(rest); n > 0 && rest[n - 1] == ' '; n--) {
                rest[n - 1] = 0;
            }
            if (strcmp(key, "INCLUDE") == 0) {
                zccRead(dir, rest, config, depth + 1);
            } else if (strcmp(key, "OPTIONS") == 0) {
                UIString both(config->options);
                append(&both, " ");
                append(&both, rest);
                config->options = both;
            } else if (strcmp(key, "CLIB") == 0) {
                config->clibs.add(rest);
            } else if (strcmp(key, "SUBTYPE") == 0) {
                config->subtypes.add(rest);
            }
            line = end ? end + 1 : NULL;
        }
    }
    core_free(data);
    core_strbuf_fini(&path);
}

/* The value of the last "-name=value" of `words`, or "". */
static const char *zccChoice(const UIStringList &words, const char *option)
{
    size_t      n = strlen(option);
    const char *chosen = "";
    for (int i = 0; i < words.count(); i++) {
        if (strncmp(words.at(i).cStr(), option, n) == 0) {
            chosen = words.at(i).cStr() + n;
        }
    }
    return chosen;
}

/* The words after the name of the entry of `entries` named `name`, appended to `out`. */
static void zccEntry(const UIStringList &entries, const char *name, UIStringList *out)
{
    size_t n = strlen(name);
    for (int i = 0; n > 0 && i < entries.count(); i++) {
        const char *e = entries.at(i).cStr();
        if (strncmp(e, name, n) == 0 && (e[n] == ' ' || e[n] == 0)) {
            zccWords(e + n, out);
            return;
        }
    }
}

/* A directory word's path: DESTDIR the root, without its quotes. */
static void zccDir(const char *word, const UIString &root, UIStringList *out)
{
    UIString dir;
    while (*word == '"' || *word == ' ') {
        word++;
    }
    if (strncmp(word, "DESTDIR", 7) == 0) {
        dir = root;
        word += 7;
    }
    append(&dir, word);
    size_t len = dir.length();
    while (len > 0 && dir.cStr()[len - 1] == '"') {
        len--;
    }
    addDir(dir.cStr(), len, out);
}

static void fromZccConfig(IDEToolIncludes *self, const IDEPlannedStep &step, const char *way,
                          const char *file, UIStringList *out)
{
    static const char *const QUOTE[] = { "-iquote", "-I" };   /* searched first */
    const char  *target = NULL, *cfg = environmentValue(step, "ZCCCFG");
    ZccConfig    config;
    UIStringList words, options;
    UIString     dir, name;
    CORE_UNUSED(self);
    CORE_UNUSED(way);
    CORE_UNUSED(file);
    for (int i = 1; i < step.arguments.count(); i++) {
        if (step.arguments.at(i).cStr()[0] == '+') {
            target = step.arguments.at(i).cStr() + 1;
        }
    }
    if (target == NULL) {   /* (the assembler's: no target) */
        return;
    }
    if (cfg != NULL) {
        dir.set(cfg);
    } else {
        CoreStrBuf path;
        core_strbuf_init(&path);
        core_strbuf_append_cstr(&path, step.location.root.cStr());
        core_path_append(&path, CORE_STR_LIT("lib/config"));
        dir.set(core_strbuf_cstr(&path));
        core_strbuf_fini(&path);
    }
    name.set(target);
    append(&name, ".cfg");
    zccRead(dir.cStr(), name.cStr(), &config, 0);
    zccWords(config.options.cStr(), &options);
    for (int i = 1; i < step.arguments.count(); i++) {
        options.add(step.arguments.at(i).cStr());
    }
    for (int i = 0; i < options.count(); i++) {
        words.add(options.at(i).cStr());
    }
    zccEntry(config.clibs, zccChoice(options, "-clib="), &words);
    zccEntry(config.subtypes, zccChoice(options, "-subtype="), &words);

    UIStringList first, system;
    bool         stdlib = true;
    for (int i = 0; i < words.count(); i++) {
        const char *w = words.at(i).cStr();
        const char *next = i + 1 < words.count() ? words.at(i + 1).cStr() : "";
        stdlib = stdlib && strcmp(w, "-nostdlib") != 0;
        if (strncmp(w, "-isystem", 8) == 0) {
            zccDir(w[8] ? w + 8 : next, step.location.root, &system);
            continue;
        }
        for (size_t q = 0; q < CORE_ARRAY_COUNT(QUOTE); q++) {
            size_t n = strlen(QUOTE[q]);
            if (strncmp(w, QUOTE[q], n) == 0) {
                zccDir(w[n] ? w + n : next, step.location.root, &first);
                break;
            }
        }
    }
    if (stdlib) {   /* zcc's own, for the classic library */
        UIString include(step.location.root);
        append(&include, "/include");
        addDir(include.cStr(), include.length(), &system);
    }
    for (int i = 0; i < first.count(); i++) {
        addDir(first.at(i).cStr(), first.at(i).length(), out);
    }
    for (int i = 0; i < system.count(); i++) {
        addDir(system.at(i).cStr(), system.at(i).length(), out);
    }
}

/* ---- gcc ------------------------------------------------------------------------ */

static void fromGcc(IDEToolIncludes *self, const IDEPlannedStep &step, const char *way,
                    const char *file, UIStringList *out)
{
    CORE_UNUSED(way);
    self->gccFor(step, file, out);
}

static void collect(PlatProcessStream stream, const char *data, size_t len, void *user)
{
    CORE_UNUSED(stream);
    core_strbuf_append((CoreStrBuf *)user, data, len);
}

/* The language gcc reads the file as, by its extension. */
static const char *gccLanguage(const char *file)
{
    static const char *const CXX[] = { "cpp", "cc", "cxx", "hpp", "hh" };
    CoreStr ext = core_path_extension(core_str_from_cstr(file));
    for (size_t i = 0; i < CORE_ARRAY_COUNT(CXX); i++) {
        if (core_str_eq_cstr(ext, CXX[i])) {
            return "c++";
        }
    }
    return "c";
}

void IDEToolIncludes::gccFor(const IDEPlannedStep &step, const char *file, UIStringList *out)
{
    static const uint64_t PUMP_NS = 100000000u, LIMIT = 100;   /* 10 s at most */
    const char *language = gccLanguage(file);
    UIString    key;
    int         at;

    if (step.arguments.count() == 0) {
        return;
    }
    key.set(step.arguments.at(0).cStr());
    append(&key, "\n");
    append(&key, language);
    at = _asked.find(key.cStr());
    if (at < 0) {
        const char *argv[] = { step.arguments.at(0).cStr(), "-E", "-v", "-x", language, "-",
                               NULL };
        CoreArray   env;
        CoreStrBuf  output, dirs;
        core_array_init(&env, sizeof(const char *));
        for (int i = 0; i < step.environment.count(); i++) {
            const char *e = step.environment.at(i).cStr();
            core_array_append(&env, &e);
        }
        const char *end = NULL;
        core_array_append(&env, &end);
        PlatProcessDesc desc;
        memset(&desc, 0, sizeof desc);
        desc.argv = argv;
        desc.env = CORE_ARRAY_DATA(&env, const char *);
        desc.merge_stderr = true;
        core_strbuf_init(&output);
        core_strbuf_init(&dirs);
        PlatProcess *p = plat_process_spawn(&desc, NULL);
        if (p != NULL) {
            uint64_t waited = 0;
            while (!plat_process_pump(p, PUMP_NS, collect, &output)) {
                if (++waited == LIMIT) {
                    plat_process_kill(p);
                }
            }
            plat_process_destroy(p);
        }
        bool        listing = false;
        const char *line = core_strbuf_cstr(&output);
        while (line && *line) {
            const char *next = strchr(line, '\n');
            size_t      len = next ? (size_t)(next - line) : strlen(line);
            while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) {
                len--;
            }
            if (strncmp(line, "End of search list.", 19) == 0) {
                listing = false;
            } else if (len >= 19 && memcmp(line + len - 19, "search starts here:", 19) == 0) {
                listing = true;
            } else if (listing && len > 1 && line[0] == ' ') {
                core_strbuf_append(&dirs, line + 1, len - 1);
                core_strbuf_append_char(&dirs, '\n');
            }
            line = next ? next + 1 : NULL;
        }
        _asked.add(key.cStr());
        _answers.add(core_strbuf_cstr(&dirs));
        at = _asked.count() - 1;
        core_strbuf_fini(&dirs);
        core_strbuf_fini(&output);
        core_array_fini(&env);
    }
    for (const char *d = _answers.at(at).cStr(); *d;) {
        const char *nl = strchr(d, '\n');
        addDir(d, (size_t)(nl - d), out);
        d = nl + 1;
    }
}

/* ---- The ways ------------------------------------------------------------------- */

static const struct {
    const char *way;   /* "env:" takes a variable's name after it */
    WayFn       read;
} WAYS[] = {
    { "z88dk-config", fromZccConfig },
    { "gcc", fromGcc },
    { "env:", fromEnvironment },
};

static int wayOf(const char *way)
{
    for (size_t i = 0; way != NULL && i < CORE_ARRAY_COUNT(WAYS); i++) {
        size_t n = strlen(WAYS[i].way);
        bool   prefix = WAYS[i].way[n - 1] == ':';
        if (prefix ? strncmp(way, WAYS[i].way, n) == 0 && way[n] != 0
                   : strcmp(way, WAYS[i].way) == 0) {
            return (int)i;
        }
    }
    return -1;
}

bool IDEToolIncludes::known(const char *way)
{
    return wayOf(way) >= 0;
}

void IDEToolIncludes::read(const IDEPlannedStep &step, const char *file, UIStringList *out)
{
    int i = step.tool != NULL ? wayOf(step.tool->includesFrom) : -1;
    if (i >= 0) {
        WAYS[i].read(this, step, step.tool->includesFrom, file, out);
    }
}
