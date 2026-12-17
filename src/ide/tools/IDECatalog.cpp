#include "ide/tools/IDECatalog.h"

#include "app/config_store.h"
#include "app/dirs.h"
#include "core/alloc.h"
#include "core/log.h"
#include "core/path.h"
#include "core/regex.h"
#include "ide/build/IDEToolIncludes.h"
#include "ide/debug/IDESymbols.h"
#include "plat/fs.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- The kinds of files ---------------------------------------------------------- */

static const char TOOLS[] = "tools";
static const char TOOLCHAINS[] = "toolchains";
static const char LIBRARIES[] = "libraries";
static const char TEMPLATES[] = "templates";
static const int  FORMAT = 1;
/* How deep option sets may name others. */
static const int  MAX_SET_DEPTH = 16;

/* The members each object may have. */
static const char *const TOOL_MEMBERS[] = {
    "format", "order", "id", "name", "platforms", "version", "description", "license",
    "licenseUrl", "homeUrl", "program", "rootVariable", "environment", "bundled", "downloads",
    "hosts", "diagnostics", "includeDirectives", "includesFrom", "settings", NULL,
};
static const char *const LIBRARY_MEMBERS[] = {
    "format", "order", "id", "name", "platforms", "version", "description", "license",
    "licenseUrl", "homeUrl", "program", "downloads", "hosts", "includes", "sources", "needs",
    "builds", NULL,
};
static const char *const DOWNLOAD_MEMBERS[] = {
    "url", "sha256", "size", "archive", "root", "keep", NULL,
};
static const char *const HOST_MEMBERS[] = { "bin", "program", "download", "keep", NULL };
static const char *const RULE_MEMBERS[] = {
    "pattern", "file", "line", "column", "severity", "code", "message", "mark", "level", "place",
    NULL,
};
static const char *const DIRECTIVES_MEMBERS[] = { "words", "labels", NULL };
static const char *const WORD_MEMBERS[] = { "word", "nested", NULL };
static const char *const SETTING_MEMBERS[] = {
    "key", "type", "default", "page", "label", "description", "values", "minimum", "maximum",
    NULL,
};
static const char *const TOOLCHAIN_MEMBERS[] = {
    "format", "order", "id", "name", "settings", "options", "profiles",
    /* the profiles' defaults */
    "object", "output", "includes", "symbols", "symbolFormat", "lines", "lineFormat",
    "environment", "entry", "entryName", "requirements", "conversions", NULL,
};
static const char *const PROFILE_MEMBERS[] = {
    "platform", "like", "variables", "object", "output", "includes", "symbols",
    "symbolFormat", "lines", "lineFormat", "environment", "entry", "entryName", "requirements",
    "conversions", "newProject", "steps", NULL,
};
static const char *const STEP_MEMBERS[] = {
    "kind", "sources", "assembler", "tool", "command", "options", "inputs", "dependencies",
    "verb", "when", "runtime", "after", "workingDir", "lines", "object", "list", "readBy",
    NULL,
};
static const char *const LIST_MEMBERS[] = { "file", "head", "line", "after", NULL };
static const char *const REQUIREMENT_MEMBERS[] = { "if", "needs", "why", NULL };
static const char *const CONVERSION_MEMBERS[] = {
    "setting", "value", "built", "engine", "verb", "address", "defaultAddress", NULL,
};
static const char *const STARTER_MEMBERS[] = { "main", "template", "files", "settings", NULL };
static const char *const BUILD_MEMBERS[] = {
    "compile", "link", "debug", "requires", "traits", "sources", NULL,
};
static const char *const VARIANT_MEMBERS[] = { "compile", "link", NULL };
static const char *const LIBRARY_REQUIREMENT_MEMBERS[] = { "when", "why", NULL };

/* Names the files use for the code's values. */
struct NamedValue {
    const char *name;
    int         value;
};

static const NamedValue STEP_KINDS[] = {
    { "compile", IDE_STEP_COMPILE }, { "link", IDE_STEP_LINK }, { "program", IDE_STEP_PROGRAM },
    { "then", IDE_STEP_THEN },        { NULL, 0 },
};
static const NamedValue DEPENDENCIES[] = {
    { "none", IDE_DEPENDENCIES_NONE }, { "make", IDE_DEPENDENCIES_MAKE },
    { "scan", IDE_DEPENDENCIES_SCAN }, { NULL, 0 },
};
static const NamedValue LABELS[] = {
    { "none", IDE_LABELS_NONE }, { "first-column", IDE_LABELS_FIRST_COLUMN },
    { "marked", IDE_LABELS_MARKED }, { NULL, 0 },
};
static const NamedValue ARCHIVES[] = {
    { "tar.xz", IDE_TOOL_TAR_XZ }, { "tar.gz", IDE_TOOL_TAR_GZ }, { "zip", IDE_TOOL_ZIP },
    { NULL, 0 },
};
static const NamedValue SEVERITIES[] = {
    { "error", IDE_SEVERITY_ERROR }, { "warning", IDE_SEVERITY_WARNING },
    { "note", IDE_SEVERITY_NOTE }, { "info", IDE_SEVERITY_INFO }, { NULL, 0 },
};
static const NamedValue SETTING_TYPES[] = {
    { "string", IDE_SETTING_STRING }, { "paths", IDE_SETTING_PATH_LIST },
    { "choice", IDE_SETTING_CHOICE }, { "bool", IDE_SETTING_BOOL },
    { "strings", IDE_SETTING_STRING_LIST }, { "int", IDE_SETTING_INT }, { NULL, 0 },
};
static const NamedValue PAGES[] = {
    { "tools", IDE_CATEGORY_TOOLS }, { "build", IDE_CATEGORY_BUILD },
    { "platform", IDE_CATEGORY_PLATFORM }, { "toolOptions", IDE_CATEGORY_FLAGS },
    { "run", IDE_CATEGORY_RUN }, { NULL, 0 },
};

/* ---- Reading a file ---------------------------------------------------------------- */

/* One file's reading: what it makes goes into the catalog's arena; the first problem ends
 * it (the file is then left out, its allocations given back). */
struct IDECatalog::Reader {
    IDECatalog &catalog;
    CoreArena  &arena;
    const char *path;
    const char *templates;   /* the catalog's templates/ */
    bool        failed;
    const CoreJsonValue *like;   /* the profile being read is like this one (its "like") */

    Reader(IDECatalog &c, const char *file, const char *templateDir)
        : catalog(c), arena(c._arena), path(file), templates(templateDir), failed(false),
          like(NULL)
    {
    }

    /* Keeps the file's first problem, at `at`'s line. */
    bool fail(const CoreJsonValue *at, const char *format, ...)
    {
        char    text[400];
        va_list args;
        if (failed) {
            return false;
        }
        va_start(args, format);
        vsnprintf(text, sizeof text, format, args);
        va_end(args);
        CoreStrBuf line;
        core_strbuf_init(&line);
        core_strbuf_append_fmt(&line, "%s:%u: %s", path, at ? (unsigned)at->line : 1u, text);
        catalog._problems.add(core_strbuf_cstr(&line));
        core_strbuf_fini(&line);
        failed = true;
        return false;
    }

    const char *copy(CoreStr text) { return core_arena_strndup(&arena, text.ptr, text.len); }
    const char *copy(const char *text) { return copy(core_str_from_cstr(text)); }

    /* Whether `object` is an object whose members are all among `allowed`. */
    bool members(const CoreJsonValue *object, const char *const *allowed, const char *what)
    {
        if (object == NULL || object->type != CORE_JSON_OBJECT) {
            return fail(object, "%s must be an object", what);
        }
        for (size_t i = 0; i < object->as.object.count; i++) {
            const char *key = object->as.object.members[i].key.ptr;
            const char *const *a = allowed;
            while (*a && strcmp(*a, key) != 0) {
                a++;
            }
            if (!*a) {
                return fail(object->as.object.members[i].value, "%s has no member \"%s\"", what,
                            key);
            }
        }
        return true;
    }

    /* `object`'s string `key` (copied), `fallback` when it has none (NULL and a problem when
     * it is `required`). */
    const char *text(const CoreJsonValue *object, const char *key, bool required,
                     const char *fallback = NULL)
    {
        const CoreJsonValue *v = core_json_object_get(object, key);
        if (v == NULL) {
            if (required) {
                fail(object, "\"%s\" is missing", key);
            }
            return fallback;
        }
        if (v->type != CORE_JSON_STRING) {
            fail(v, "\"%s\" must be a string", key);
            return NULL;
        }
        return copy(v->as.string);
    }

    bool flag(const CoreJsonValue *object, const char *key, bool fallback)
    {
        const CoreJsonValue *v = core_json_object_get(object, key);
        if (v == NULL) {
            return fallback;
        }
        if (v->type != CORE_JSON_BOOL) {
            return fail(v, "\"%s\" must be true or false", key);
        }
        return v->as.boolean;
    }

    int64_t number(const CoreJsonValue *object, const char *key, int64_t fallback, int64_t low,
                   int64_t high)
    {
        const CoreJsonValue *v = core_json_object_get(object, key);
        if (v == NULL) {
            return fallback;
        }
        if (v->type != CORE_JSON_NUMBER || !v->as.number.is_integer ||
            v->as.number.integer < low || v->as.number.integer > high) {
            fail(v, "\"%s\" must be a whole number from %.0f to %.0f", key, (double)low,
                 (double)high);
            return fallback;
        }
        return v->as.number.integer;
    }

    /* `object`'s `key`, one of `names`; `fallback` when it has none (a problem when
     * `fallback` is -1). */
    int named(const CoreJsonValue *object, const char *key, const NamedValue *names,
              int fallback)
    {
        const CoreJsonValue *v = core_json_object_get(object, key);
        CoreStrBuf           list;
        if (v == NULL) {
            if (fallback < 0) {
                fail(object, "\"%s\" is missing", key);
            }
            return fallback < 0 ? 0 : fallback;
        }
        for (const NamedValue *n = names; v->type == CORE_JSON_STRING && n->name; n++) {
            if (core_str_eq_cstr(v->as.string, n->name)) {
                return n->value;
            }
        }
        core_strbuf_init(&list);
        for (const NamedValue *n = names; n->name; n++) {
            core_strbuf_append_fmt(&list, "%s\"%s\"", n == names ? "" : ", ", n->name);
        }
        fail(v, "\"%s\" must be one of %s", key, core_strbuf_cstr(&list));
        core_strbuf_fini(&list);
        return 0;
    }

    /* An array of strings, copied, NULL-terminated; `fallback` when `object` has no `key`. */
    const char *const *strings(const CoreJsonValue *object, const char *key,
                               const char *const *fallback = NULL)
    {
        const CoreJsonValue *v = core_json_object_get(object, key);
        if (v == NULL) {
            return fallback;
        }
        return stringArray(v, key);
    }

    const char *const *stringArray(const CoreJsonValue *v, const char *what)
    {
        const char **out;
        if (v->type != CORE_JSON_ARRAY) {
            fail(v, "\"%s\" must be a list of strings", what);
            return NULL;
        }
        out = CORE_ARENA_NEW_ARRAY(&arena, const char *, v->as.array.count + 1);
        for (size_t i = 0; i < v->as.array.count; i++) {
            if (v->as.array.items[i]->type != CORE_JSON_STRING) {
                fail(v->as.array.items[i], "\"%s\" must be a list of strings", what);
                return NULL;
            }
            out[i] = copy(v->as.array.items[i]->as.string);
        }
        return out;
    }

    /* A list of strings as one text, `separator` between. */
    const char *joined(const char *const *list, char separator)
    {
        CoreStrBuf  text;
        const char *out;
        core_strbuf_init(&text);
        for (const char *const *p = list; p && *p; p++) {
            if (p != list) {
                core_strbuf_append_char(&text, separator);
            }
            core_strbuf_append_cstr(&text, *p);
        }
        out = copy(core_strbuf_view(&text));
        core_strbuf_fini(&text);
        return out;
    }

    /* JSON value `v` written as text (a setting's default). */
    const char *jsonText(const CoreJsonValue *v)
    {
        CoreStrBuf     text;
        CoreJsonWriter w;
        const char    *out;
        core_strbuf_init(&text);
        core_json_writer_init(&w, &text, 0);
        core_json_write_value(&w, v);
        out = copy(core_strbuf_view(&text));
        core_strbuf_fini(&text);
        return out;
    }

    /* "setting=value" into its two parts ("!" kept on the value); false if it is not so. */
    bool condition(const CoreJsonValue *at, const char *text, const char **setting,
                   const char **value)
    {
        const char *equals = text ? strchr(text, '=') : NULL;
        if (equals == NULL || equals == text || equals[1] == '\0') {
            return fail(at, "\"%s\" must be setting=value", text ? text : "");
        }
        *setting = copy(core_str_make(text, (size_t)(equals - text)));
        *value = copy(equals + 1);
        return true;
    }

    bool checkFormat(const CoreJsonValue *root)
    {
        int64_t format = number(root, "format", -1, 0, 1000000);
        if (format != FORMAT) {
            return fail(root, "\"format\" must be %d", FORMAT);
        }
        return !failed;
    }

    /* ---- Tools ---- */

    const IDEToolDownload *download(const CoreJsonValue *downloads, const CoreJsonValue *host,
                                    const char *hostName)
    {
        const char          *name = text(host, "download", false);
        const CoreJsonValue *d = name ? core_json_object_get(downloads, name) : NULL;
        IDEToolDownload     *out;
        const char *const   *keep, *const *hostKeep;
        int                  n = 0;
        if (name == NULL) {
            return NULL;
        }
        if (d == NULL) {
            fail(host, "%s: no download \"%s\" in \"downloads\"", hostName, name);
            return NULL;
        }
        if (!members(d, DOWNLOAD_MEMBERS, "a download")) {
            return NULL;
        }
        out = CORE_ARENA_NEW(&arena, IDEToolDownload);
        out->url = text(d, "url", true);
        out->sha256 = text(d, "sha256", true);
        out->size = (uint64_t)number(d, "size", -1, 1, CORE_INT64_MAX);
        out->format = (IDEToolArchiveFormat)named(d, "archive", ARCHIVES, -1);
        out->root = text(d, "root", false, "");
        keep = strings(d, "keep");
        hostKeep = strings(host, "keep");
        if (keep || hostKeep) {   /* what every host keeps, and this one's own */
            const char **all;
            int          count = 0;
            for (const char *const *k = keep; k && *k; k++) {
                count++;
            }
            for (const char *const *k = hostKeep; k && *k; k++) {
                count++;
            }
            all = CORE_ARENA_NEW_ARRAY(&arena, const char *, (size_t)count + 1);
            for (const char *const *k = hostKeep; k && *k; k++) {
                all[n++] = *k;
            }
            for (const char *const *k = keep; k && *k; k++) {
                all[n++] = *k;
            }
            out->keep = all;
        }
        if (!failed && (strncmp(out->url, "https://", 8) != 0 || strlen(out->sha256) != 64)) {
            fail(d, "a download needs an https:// URL and a SHA-256 of 64 digits");
        }
        return out;
    }

    void hosts(const CoreJsonValue *root, IDEToolInfo *tool)
    {
        const CoreJsonValue *hosts = core_json_object_get(root, "hosts");
        const CoreJsonValue *downloads = core_json_object_get(root, "downloads");
        IDEToolHost         *out;
        if (hosts == NULL || hosts->type != CORE_JSON_OBJECT || hosts->as.object.count == 0) {
            fail(hosts ? hosts : root, "\"hosts\" must name the hosts and where the programs are");
            return;
        }
        if (downloads != NULL && downloads->type != CORE_JSON_OBJECT) {
            fail(downloads, "\"downloads\" must be an object");
            return;
        }
        out = CORE_ARENA_NEW_ARRAY(&arena, IDEToolHost, hosts->as.object.count);
        for (size_t i = 0; i < hosts->as.object.count && !failed; i++) {
            const CoreJsonValue *h = hosts->as.object.members[i].value;
            if (!members(h, HOST_MEMBERS, "a host")) {
                return;
            }
            out[i].host = copy(hosts->as.object.members[i].key);
            out[i].bin = text(h, "bin", true);
            out[i].program = text(h, "program", false);
            out[i].download = download(downloads, h, out[i].host);
        }
        tool->hosts = out;
        tool->hostCount = (int)hosts->as.object.count;
    }

    const IDEDiagnosticFormat *diagnostics(const CoreJsonValue *root, const char *id)
    {
        const CoreJsonValue *rules = core_json_object_get(root, "diagnostics");
        IDEDiagnosticFormat *out = CORE_ARENA_NEW(&arena, IDEDiagnosticFormat);
        IDEDiagnosticRule   *list;
        size_t               count = rules ? rules->as.array.count : 0;
        out->id = id;
        if (rules == NULL) {
            return out;   /* nothing it says is read */
        }
        if (rules->type != CORE_JSON_ARRAY) {
            fail(rules, "\"diagnostics\" must be a list of rules");
            return out;
        }
        list = CORE_ARENA_NEW_ARRAY(&arena, IDEDiagnosticRule, count);
        for (size_t i = 0; i < count && !failed; i++) {
            const CoreJsonValue *r = rules->as.array.items[i];
            IDEDiagnosticRule   &rule = list[i];
            CoreError            err;
            CoreRegex           *re;
            if (!members(r, RULE_MEMBERS, "a rule")) {
                break;
            }
            rule.pattern = text(r, "pattern", true);
            if (rule.pattern == NULL) {
                break;
            }
            re = core_regex_compile(rule.pattern, strlen(rule.pattern), 0, &err);
            if (re == NULL) {
                fail(r, "\"pattern\": %s", err.message);
                break;
            }
            int groups = core_regex_groups(re);
            core_regex_destroy(re);
            rule.kind = core_json_object_get(r, "mark")    ? IDE_RULE_MARK
                        : core_json_object_get(r, "place") ? IDE_RULE_PLACE
                                                           : IDE_RULE_DIAGNOSTIC;
            rule.severity = (IDESeverity)named(r, rule.kind == IDE_RULE_MARK ? "mark" : "level",
                                               SEVERITIES, IDE_SEVERITY_NONE);
            rule.file = (int)number(r, "file", 0, 1, groups);
            rule.line = (int)number(r, "line", 0, 1, groups);
            rule.column = (int)number(r, "column", 0, 1, groups);
            rule.word = (int)number(r, "severity", 0, 1, groups);
            rule.code = (int)number(r, "code", 0, 1, groups);
            rule.message = (int)number(r, "message", 0, 1, groups);
        }
        out->rules = list;
        out->ruleCount = (int)count;
        return out;
    }

    const IDEIncludeDirectives *directives(const CoreJsonValue *root)
    {
        const CoreJsonValue *d = core_json_object_get(root, "includeDirectives"), *words;
        IDEIncludeDirectives    *out;
        IDEIncludeDirective      *list;
        if (d == NULL) {
            return NULL;
        }
        if (!members(d, DIRECTIVES_MEMBERS, "\"includeDirectives\"")) {
            return NULL;
        }
        words = core_json_object_get(d, "words");
        if (words == NULL || words->type != CORE_JSON_ARRAY || words->as.array.count == 0) {
            fail(words ? words : d, "\"words\" must be a list of directives");
            return NULL;
        }
        out = CORE_ARENA_NEW(&arena, IDEIncludeDirectives);
        list = CORE_ARENA_NEW_ARRAY(&arena, IDEIncludeDirective, words->as.array.count);
        for (size_t i = 0; i < words->as.array.count && !failed; i++) {
            const CoreJsonValue *w = words->as.array.items[i];
            if (members(w, WORD_MEMBERS, "a directive")) {
                list[i].word = text(w, "word", true);
                list[i].nested = flag(w, "nested", false);
            }
        }
        out->words = list;
        out->count = (int)words->as.array.count;
        out->labels = (IDEIncludeLabels)named(d, "labels", LABELS, IDE_LABELS_NONE);
        return out;
    }

    /* What a tool's file and a library's share: the tool. */
    IDEToolInfo *toolOf(const CoreJsonValue *root, bool library)
    {
        IDEToolInfo       *tool = CORE_ARENA_NEW(&arena, IDEToolInfo);
        const char *const *platforms;
        tool->id = text(root, "id", true);
        tool->name = text(root, "name", true);
        tool->order = (int)number(root, "order", 1000, 0, 1000000);
        platforms = strings(root, "platforms");
        if (!failed && (platforms == NULL || platforms[0] == NULL)) {
            fail(root, "\"platforms\" must name the platforms it builds for");
        }
        for (const char *const *p = platforms; !failed && p && *p; p++) {
            if (!IDEToolchains::isPlatform(*p)) {
                fail(core_json_object_get(root, "platforms"), "no platform \"%s\"", *p);
            }
        }
        tool->platforms = joined(platforms, ';');
        tool->program = text(root, "program", true);
        tool->rootVariable = library ? NULL : text(root, "rootVariable", false);
        tool->environment = library ? NULL : strings(root, "environment");
        tool->version = text(root, "version", false, "");
        tool->description = text(root, "description", false, "");
        tool->license = text(root, "license", false, "");
        tool->licenseUrl = text(root, "licenseUrl", false, "");
        tool->homeUrl = text(root, "homeUrl", false, "");
        tool->bundled = library ? false : flag(root, "bundled", false);
        tool->library = library;
        hosts(root, tool);
        tool->diagnostics = diagnostics(root, tool->id);
        tool->includes = library ? NULL : directives(root);
        tool->includesFrom = library ? NULL : text(root, "includesFrom", false);
        if (!failed && tool->includesFrom && !IDEToolIncludes::known(tool->includesFrom)) {
            fail(core_json_object_get(root, "includesFrom"), "no way \"%s\" to read includes",
                 tool->includesFrom);
        }
        return tool;
    }

    /* ---- Settings ---- */

    const IDESettingValue *choices(const CoreJsonValue *setting)
    {
        const CoreJsonValue *values = core_json_object_get(setting, "values");
        IDESettingValue     *out;
        if (values == NULL || values->type != CORE_JSON_ARRAY || values->as.array.count == 0) {
            fail(values ? values : setting, "a choice needs \"values\": [[value, label], ...]");
            return NULL;
        }
        out = CORE_ARENA_NEW_ARRAY(&arena, IDESettingValue, values->as.array.count + 1);
        for (size_t i = 0; i < values->as.array.count; i++) {
            const CoreJsonValue *v = values->as.array.items[i];
            if (v->type != CORE_JSON_ARRAY || v->as.array.count != 2 ||
                v->as.array.items[0]->type != CORE_JSON_STRING ||
                v->as.array.items[1]->type != CORE_JSON_STRING) {
                fail(v, "a value of a choice is [value, label]");
                return NULL;
            }
            out[i].value = copy(v->as.array.items[0]->as.string);
            out[i].label = copy(v->as.array.items[1]->as.string);
        }
        return out;
    }

    /* The settings of a file (`owner`: its kind and id), for `platforms`. */
    void settings(const CoreJsonValue *root, const char *owner, const char *platforms)
    {
        const CoreJsonValue *list = core_json_object_get(root, "settings");
        if (list == NULL) {
            return;
        }
        if (list->type != CORE_JSON_ARRAY) {
            fail(list, "\"settings\" must be a list");
            return;
        }
        for (size_t i = 0; i < list->as.array.count && !failed; i++) {
            const CoreJsonValue *s = list->as.array.items[i], *def;
            IDESettingInfo      *info = CORE_ARENA_NEW(&arena, IDESettingInfo);
            CoreError            why;
            if (!members(s, SETTING_MEMBERS, "a setting")) {
                return;
            }
            info->key = text(s, "key", true);
            info->type = (IDESettingType)named(s, "type", SETTING_TYPES, -1);
            info->category = (IDESettingCategory)named(s, "page", PAGES, -1);
            info->platform = platforms;
            info->label = text(s, "label", true);
            info->description = text(s, "description", false, "");
            info->choices = info->type == IDE_SETTING_CHOICE ? IDE_CHOICES_FIXED
                                                             : IDE_CHOICES_NONE;
            info->values = info->type == IDE_SETTING_CHOICE ? choices(s) : NULL;
            info->minimum = (int)number(s, "minimum", 0, INT32_MIN, INT32_MAX);
            info->maximum = (int)number(s, "maximum", 0, INT32_MIN, INT32_MAX);
            def = core_json_object_get(s, "default");
            if (failed) {
                return;
            }
            if (info->key[0] == '$' || strchr(info->key, ' ') != NULL) {
                fail(s, "\"%s\" cannot be a setting's key", info->key);
                return;
            }
            if (def == NULL) {
                fail(s, "\"default\" is missing");
                return;
            }
            core_error_clear(&why);
            if (!IDESettingsSchema::check(*info, NULL, *def, &why)) {
                fail(def, "\"default\": %s", why.message);
                return;
            }
            info->defaultJson = jsonText(def);
            if (IDESettingsSchema::findBuiltIn(info->key) != NULL) {
                fail(s, "\"%s\" is a setting of the IDE's own", info->key);
                return;
            }
            core_array_append(&catalog._settings, &info);
            core_array_append(&catalog._owners, &owner);
        }
    }

    /* ---- Toolchains ---- */

    /* `rows` (a list of rows, names of `sets` and places) appended to `out` as option
     * rows. */
    void rows(const CoreJsonValue *list, const CoreJsonValue *sets, CoreArray *out, int depth)
    {
        if (list->type != CORE_JSON_ARRAY) {
            fail(list, "options must be a list of rows and names of sets");
            return;
        }
        for (size_t i = 0; i < list->as.array.count && !failed; i++) {
            const CoreJsonValue *r = list->as.array.items[i];
            IDEToolchainOption   row = { NULL, NULL, NULL, NULL };
            if (r->type == CORE_JSON_STRING && r->as.string.ptr[0] == '$') {
                if (!core_str_eq_cstr(r->as.string, IDE_LIBRARIES_COMPILE) &&
                    !core_str_eq_cstr(r->as.string, IDE_LIBRARIES_LINK)) {
                    fail(r, "no place \"%s\" (\"" IDE_LIBRARIES_COMPILE "\", \""
                            IDE_LIBRARIES_LINK "\")", r->as.string.ptr);
                    return;
                }
                row.setting = copy(r->as.string);
                row.arguments = "";
                core_array_append(out, &row);
            } else if (r->type == CORE_JSON_STRING) {
                const CoreJsonValue *set = core_json_object_get(sets, r->as.string.ptr);
                if (set == NULL) {
                    fail(r, "no option set \"%s\"", r->as.string.ptr);
                    return;
                }
                if (depth >= MAX_SET_DEPTH) {
                    fail(r, "option sets name each other in a circle");
                    return;
                }
                rows(set, sets, out, depth + 1);
            } else if (r->type == CORE_JSON_ARRAY && r->as.array.count >= 3 &&
                       r->as.array.count <= 4 &&
                       r->as.array.items[0]->type == CORE_JSON_STRING &&
                       (r->as.array.items[1]->type == CORE_JSON_STRING ||
                        r->as.array.items[1]->type == CORE_JSON_NULL) &&
                       r->as.array.items[2]->type == CORE_JSON_STRING &&
                       (r->as.array.count < 4 ||
                        r->as.array.items[3]->type == CORE_JSON_STRING)) {
                row.setting = copy(r->as.array.items[0]->as.string);
                row.value = r->as.array.items[1]->type == CORE_JSON_STRING
                                ? copy(r->as.array.items[1]->as.string)
                                : NULL;
                row.arguments = copy(r->as.array.items[2]->as.string);
                row.when = r->as.array.count == 4 ? copy(r->as.array.items[3]->as.string)
                                                  : NULL;
                core_array_append(out, &row);
            } else {
                fail(r, "a row is [setting, value or null, arguments] or [..., when]");
                return;
            }
        }
    }

    /* `object`'s `key` as option rows ending with a NULL setting; NULL when it has none. */
    const IDEToolchainOption *options(const CoreJsonValue *object, const char *key,
                                      const CoreJsonValue *sets)
    {
        const CoreJsonValue *list = core_json_object_get(object, key);
        CoreArray            out;
        IDEToolchainOption  *rowsOut;
        if (list == NULL) {
            return NULL;
        }
        core_array_init(&out, sizeof(IDEToolchainOption));
        rows(list, sets, &out, 0);
        rowsOut = CORE_ARENA_NEW_ARRAY(&arena, IDEToolchainOption, out.count + 1);
        if (out.count > 0) {
            memcpy(rowsOut, out.data, out.count * sizeof(IDEToolchainOption));
        }
        core_array_fini(&out);
        return rowsOut;
    }

    void step(const CoreJsonValue *s, const CoreJsonValue *sets, IDEToolchainStep *out)
    {
        if (!members(s, STEP_MEMBERS, "a step")) {
            return;
        }
        out->kind = (IDEStepKind)named(s, "kind", STEP_KINDS, -1);
        out->sources = text(s, "sources",
                            out->kind == IDE_STEP_COMPILE || out->kind == IDE_STEP_PROGRAM);
        out->assembler = text(s, "assembler", false);
        out->tool = text(s, "tool", true);
        out->command = text(s, "command", true);
        out->options = options(s, "options", sets);
        out->inputs = text(s, "inputs", false, "");
        out->dependencies =
            (IDEDependencies)named(s, "dependencies", DEPENDENCIES, IDE_DEPENDENCIES_NONE);
        out->verb = text(s, "verb", true);
        out->when = text(s, "when", false);
        out->runtime = options(s, "runtime", sets);
        out->after = options(s, "after", sets);
        out->workingDir = text(s, "workingDir", false);
        out->lines = text(s, "lines", false);
        out->object = text(s, "object", false);
        out->list = list(core_json_object_get(s, "list"), sets);
        if (out->list != NULL && out->kind != IDE_STEP_LINK) {
            fail(s, "only a \"link\" step has a \"list\"");
        }
        out->readBy = text(s, "readBy", false);
        if (out->readBy != NULL && out->kind != IDE_STEP_COMPILE) {
            fail(s, "only a \"compile\" step has a \"readBy\"");
        }
    }

    /* A LINK step's "list", or NULL if none. */
    const IDEToolchainList *list(const CoreJsonValue *l, const CoreJsonValue *sets)
    {
        IDEToolchainList *out;
        if (l == NULL || !members(l, LIST_MEMBERS, "a list")) {
            return NULL;
        }
        out = CORE_ARENA_NEW(&arena, IDEToolchainList);
        out->file = text(l, "file", true);
        out->head = text(l, "head", false);
        out->line = text(l, "line", true);
        out->after = options(l, "after", sets);
        return out;
    }

    const IDEToolchainRequirement *requirements(const CoreJsonValue *list)
    {
        IDEToolchainRequirement *out;
        size_t                   count = list ? list->as.array.count : 0;
        if (list != NULL && list->type != CORE_JSON_ARRAY) {
            fail(list, "\"requirements\" must be a list");
            return NULL;
        }
        out = CORE_ARENA_NEW_ARRAY(&arena, IDEToolchainRequirement, count + 1);
        for (size_t i = 0; i < count && !failed; i++) {
            const CoreJsonValue *r = list->as.array.items[i];
            if (members(r, REQUIREMENT_MEMBERS, "a requirement")) {
                condition(r, text(r, "if", true), &out[i].setting, &out[i].value);
                condition(r, text(r, "needs", true), &out[i].needs, &out[i].needsValue);
                out[i].why = text(r, "why", true);
            }
        }
        return out;
    }

    void conversions(const CoreJsonValue *list, IDEToolchain *out)
    {
        IDEProgramConversion *c;
        if (list == NULL) {
            return;
        }
        if (list->type != CORE_JSON_ARRAY) {
            fail(list, "\"conversions\" must be a list");
            return;
        }
        c = CORE_ARENA_NEW_ARRAY(&arena, IDEProgramConversion, list->as.array.count);
        for (size_t i = 0; i < list->as.array.count && !failed; i++) {
            const CoreJsonValue *v = list->as.array.items[i];
            const char          *engine, *address;
            if (!members(v, CONVERSION_MEMBERS, "a conversion")) {
                return;
            }
            c[i].setting = text(v, "setting", true);
            c[i].value = text(v, "value", true);
            c[i].built = text(v, "built", true);
            c[i].verb = text(v, "verb", true);
            c[i].address = text(v, "address", false);
            address = text(v, "defaultAddress", false, "0");
            engine = text(v, "engine", true);
            if (failed) {
                return;
            }
            c[i].defaultAddress = (uint32_t)strtoul(address, NULL, 0);
            c[i].convert = IDEToolchains::converter(engine);
            if (c[i].convert == NULL) {
                fail(v, "no conversion engine \"%s\"", engine);
            }
        }
        out->conversions = c;
        out->conversionCount = (int)list->as.array.count;
    }

    /* Template `name` of the catalog's templates/ (its absolute path), or NULL (told) if it
     * is not there. */
    const char *templateFile(const CoreJsonValue *at, const char *name)
    {
        CoreStrBuf   file;
        PlatFileInfo info;
        const char  *out = NULL;
        core_strbuf_init(&file);
        core_strbuf_append_cstr(&file, templates);
        core_path_append(&file, core_str_from_cstr(name));
        if (plat_file_info(core_strbuf_cstr(&file), &info, NULL) != CORE_STATUS_OK ||
            info.is_dir) {
            fail(at, "no template %s", core_strbuf_cstr(&file));
        } else {
            out = copy(core_strbuf_view(&file));
        }
        core_strbuf_fini(&file);
        return out;
    }

    /* "files": the project's other files, each its path and its template's name. */
    const char *const *starterFiles(const CoreJsonValue *files)
    {
        const char **out;
        size_t       i;
        if (files == NULL) {
            return NULL;
        }
        if (files->type != CORE_JSON_OBJECT) {
            fail(files, "\"files\" must be an object of paths and templates");
            return NULL;
        }
        out = CORE_ARENA_NEW_ARRAY(&arena, const char *, files->as.object.count * 2 + 1);
        for (i = 0; i < files->as.object.count; i++) {
            const CoreJsonMember *m = &files->as.object.members[i];
            if (m->value->type != CORE_JSON_STRING) {
                fail(m->value, "\"files\": the template of %s must be a string", m->key.ptr);
                return NULL;
            }
            out[i * 2] = copy(m->key);
            out[i * 2 + 1] = templateFile(m->value, m->value->as.string.ptr);
        }
        out[files->as.object.count * 2] = NULL;
        return out;
    }

    void starter(const CoreJsonValue *s, IDEToolchainStarter *out)
    {
        const CoreJsonValue *settings;
        const char          *name;
        if (s == NULL || !members(s, STARTER_MEMBERS, "\"newProject\"")) {
            return;
        }
        out->main = text(s, "main", true);
        name = text(s, "template", true);
        settings = core_json_object_get(s, "settings");
        if (settings != NULL && settings->type != CORE_JSON_OBJECT) {
            fail(settings, "\"settings\" must be an object of settings");
        }
        out->settings = settings ? jsonText(settings) : "{}";
        if (failed) {
            return;
        }
        out->templateFile = templateFile(s, name);
        out->files = starterFiles(core_json_object_get(s, "files"));
    }

    /* A member of the profile, else of the profile it is like, or NULL. */
    const CoreJsonValue *own(const CoreJsonValue *profile, const char *key) const
    {
        const CoreJsonValue *v = core_json_object_get(profile, key);
        return v != NULL || like == NULL ? v : core_json_object_get(like, key);
    }

    /* A member of the profile (or the one it is like), or the file's default for every
     * profile. */
    const CoreJsonValue *member(const CoreJsonValue *profile, const CoreJsonValue *root,
                                const char *key) const
    {
        const CoreJsonValue *v = own(profile, key);
        return v ? v : core_json_object_get(root, key);
    }

    /* The profile of the file that `p`'s "like" names by its platform (itself not like
     * another), or NULL without one. */
    const CoreJsonValue *likeOf(const CoreJsonValue *p, const CoreJsonValue *root)
    {
        const CoreJsonValue *profiles = core_json_object_get(root, "profiles");
        const char          *platform = text(p, "like", false);
        if (platform == NULL) {
            return NULL;
        }
        for (size_t i = 0; i < profiles->as.array.count; i++) {
            const CoreJsonValue *q = profiles->as.array.items[i];
            const CoreJsonValue *its = core_json_object_get(q, "platform");
            if (q != p && its != NULL && its->type == CORE_JSON_STRING &&
                strcmp(its->as.string.ptr, platform) == 0) {
                if (core_json_object_get(q, "like") != NULL) {
                    fail(p, "\"like\": the %s profile is like another itself", platform);
                }
                return q;
            }
        }
        fail(p, "\"like\": no %s profile in the file", platform);
        return NULL;
    }

    /* The profile's variables ("name=value", NULL-terminated; NULL: none): the one it is
     * like's, its own over them. */
    const char *const *variables(const CoreJsonValue *p)
    {
        const CoreJsonValue *objects[2] = {
            like ? core_json_object_get(like, "variables") : NULL,
            core_json_object_get(p, "variables"),
        };
        const char **out;
        size_t       count = 0, n = 0;
        for (int o = 0; o < 2; o++) {
            if (objects[o] != NULL && objects[o]->type != CORE_JSON_OBJECT) {
                fail(objects[o], "\"variables\" must be an object of strings");
                return NULL;
            }
            count += objects[o] ? objects[o]->as.object.count : 0u;
        }
        if (count == 0) {
            return NULL;
        }
        out = CORE_ARENA_NEW_ARRAY(&arena, const char *, count + 1);
        for (int o = 0; o < 2; o++) {
            for (size_t i = 0; objects[o] != NULL && i < objects[o]->as.object.count; i++) {
                const CoreJsonMember *m = &objects[o]->as.object.members[i];
                CoreStrBuf            item;
                size_t                at = 0;
                if (m->value->type != CORE_JSON_STRING) {
                    fail(m->value, "\"variables\" must be an object of strings");
                    return NULL;
                }
                while (at < n && !(strncmp(out[at], m->key.ptr, m->key.len) == 0 &&
                                   out[at][m->key.len] == '=')) {
                    at++;   /* the one it is like's, replaced */
                }
                core_strbuf_init(&item);
                core_strbuf_append_fmt(&item, "%s=%s", m->key.ptr, m->value->as.string.ptr);
                out[at] = copy(core_strbuf_view(&item));
                core_strbuf_fini(&item);
                n = at == n ? n + 1 : n;
            }
        }
        out[n] = NULL;
        return out;
    }

    const char *profileText(const CoreJsonValue *profile, const CoreJsonValue *root,
                            const char *key)
    {
        const CoreJsonValue *v = member(profile, root, key);
        if (v != NULL && v->type != CORE_JSON_STRING) {
            fail(v, "\"%s\" must be a string", key);
            return NULL;
        }
        return v ? copy(v->as.string) : NULL;
    }

    /* A profile of the file `root`: the one it is like (`like`) read only while it is read. */
    IDEToolchain *profile(const CoreJsonValue *p, const CoreJsonValue *root, const char *id,
                          const char *name, int order)
    {
        IDEToolchain *t;
        if (!members(p, PROFILE_MEMBERS, "a profile")) {
            return NULL;
        }
        like = likeOf(p, root);
        t = profileOf(p, root, id, name, order);
        like = NULL;
        return t;
    }

    IDEToolchain *profileOf(const CoreJsonValue *p, const CoreJsonValue *root, const char *id,
                            const char *name, int order)
    {
        const CoreJsonValue *sets = core_json_object_get(root, "options"), *steps, *v;
        IDEToolchain        *t = CORE_ARENA_NEW(&arena, IDEToolchain);
        IDEToolchainStep    *list;
        t->id = id;
        t->name = name;
        t->order = order;
        t->platform = text(p, "platform", true);
        t->variables = variables(p);
        if (t->platform && !IDEToolchains::isPlatform(t->platform)) {
            fail(p, "no platform \"%s\"", t->platform);
        }
        t->object = profileText(p, root, "object");
        t->output = profileText(p, root, "output");
        t->symbols = profileText(p, root, "symbols");
        t->symbolFormat = profileText(p, root, "symbolFormat");
        t->lines = profileText(p, root, "lines");
        t->lineFormat = profileText(p, root, "lineFormat");
        t->entry = profileText(p, root, "entry");
        t->entryName = profileText(p, root, "entryName");
        v = member(p, root, "includes");
        t->includes = v ? stringArray(v, "includes") : NULL;
        v = member(p, root, "environment");
        t->environment = v ? stringArray(v, "environment") : NULL;
        t->requirements = requirements(member(p, root, "requirements"));
        conversions(member(p, root, "conversions"), t);
        starter(core_json_object_get(p, "newProject"), &t->starter);
        if (!failed && t->output == NULL) {
            fail(p, "\"output\" is missing");
        }
        if (!failed && t->entry != NULL) {
            CoreError  err;
            CoreRegex *re = core_regex_compile(t->entry, strlen(t->entry), 0, &err);
            if (re == NULL) {
                fail(member(p, root, "entry"), "\"entry\": %s", err.message);
            }
            core_regex_destroy(re);
        }
        if (!failed && t->entry != NULL && t->entryName == NULL) {
            fail(p, "\"entry\" needs its \"entryName\"");
        }
        static const char *const FORMATS[] = { "symbolFormat", "lineFormat" };
        const char *formats[] = { t->symbolFormat, t->lineFormat };
        for (int f = 0; f < 2 && !failed; f++) {
            if (formats[f] != NULL && !IDESymbols::knows(formats[f])) {
                fail(member(p, root, FORMATS[f]), "no reader of debugging information \"%s\"",
                     formats[f]);
            }
        }
        steps = own(p, "steps");
        if (!failed && (steps == NULL || steps->type != CORE_JSON_ARRAY ||
                        steps->as.array.count == 0 ||
                        steps->as.array.count > IDE_TOOLCHAIN_MAX_STEPS)) {
            fail(steps ? steps : p, "\"steps\" must be a list of 1 to %d steps",
                 IDE_TOOLCHAIN_MAX_STEPS);
        }
        if (failed) {
            return NULL;
        }
        list = CORE_ARENA_NEW_ARRAY(&arena, IDEToolchainStep, steps->as.array.count);
        for (size_t i = 0; i < steps->as.array.count && !failed; i++) {
            step(steps->as.array.items[i], sets, &list[i]);
            if (!failed && list[i].kind == IDE_STEP_THEN &&
                (i == 0 || (list[i - 1].kind != IDE_STEP_COMPILE &&
                            list[i - 1].kind != IDE_STEP_LINK &&
                            list[i - 1].kind != IDE_STEP_THEN))) {
                fail(steps->as.array.items[i], "a \"then\" step goes on with a \"compile\", "
                                               "\"link\" or \"then\" step before it");
            }
        }
        t->steps = list;
        t->stepCount = (int)steps->as.array.count;
        return failed ? NULL : t;
    }

    void toolchain(const CoreJsonValue *root, CoreArray *out)
    {
        const CoreJsonValue *profiles, *sets;
        const char          *id, *name;
        int                  order;
        CoreStrBuf           platforms;
        if (!members(root, TOOLCHAIN_MEMBERS, "a toolchain")) {
            return;
        }
        id = text(root, "id", true);
        name = text(root, "name", true);
        order = (int)number(root, "order", 1000, 0, 1000000);
        sets = core_json_object_get(root, "options");
        if (sets != NULL && sets->type != CORE_JSON_OBJECT) {
            fail(sets, "\"options\" must be an object of option sets");
        }
        profiles = core_json_object_get(root, "profiles");
        if (!failed && (profiles == NULL || profiles->type != CORE_JSON_ARRAY ||
                        profiles->as.array.count == 0)) {
            fail(profiles ? profiles : root, "\"profiles\" must be a list of profiles");
        }
        core_strbuf_init(&platforms);
        for (size_t i = 0; !failed && i < profiles->as.array.count; i++) {
            IDEToolchain *t = profile(profiles->as.array.items[i], root, id, name, order);
            if (t != NULL) {
                core_array_append(out, &t);
                core_strbuf_append_fmt(&platforms, "%s%s", i > 0 ? ";" : "", t->platform);
            }
        }
        if (!failed) {
            settings(root, ownerOf(TOOLCHAINS, id), copy(core_strbuf_view(&platforms)));
        }
        core_strbuf_fini(&platforms);
    }

    /* ---- Libraries ---- */

    void variant(const CoreJsonValue *object, IDELibraryBuild *out, int which)
    {
        out->compile[which] = text(object, "compile", false, out->compile[0]);
        out->link[which] = text(object, "link", false, out->link[0]);
    }

    void build(const CoreJsonValue *b, const char *toolchain, IDELibraryBuild *out)
    {
        const CoreJsonValue *debug, *required;
        if (!members(b, BUILD_MEMBERS, "a library's build")) {
            return;
        }
        out->toolchain = toolchain;
        out->compile[IDE_LIBRARY_RELEASE] = "";
        out->link[IDE_LIBRARY_RELEASE] = "";
        variant(b, out, IDE_LIBRARY_RELEASE);
        debug = core_json_object_get(b, "debug");
        out->compile[IDE_LIBRARY_DEBUG] = out->compile[IDE_LIBRARY_RELEASE];
        out->link[IDE_LIBRARY_DEBUG] = out->link[IDE_LIBRARY_RELEASE];
        if (debug != NULL && members(debug, VARIANT_MEMBERS, "\"debug\"")) {
            out->compile[IDE_LIBRARY_DEBUG] =
                text(debug, "compile", false, out->compile[IDE_LIBRARY_RELEASE]);
            out->link[IDE_LIBRARY_DEBUG] =
                text(debug, "link", false, out->link[IDE_LIBRARY_RELEASE]);
        }
        required = core_json_object_get(b, "requires");
        if (required != NULL && required->type != CORE_JSON_ARRAY) {
            fail(required, "\"requires\" must be a list");
            return;
        }
        if (required != NULL) {
            IDELibraryRequirement *r =
                CORE_ARENA_NEW_ARRAY(&arena, IDELibraryRequirement, required->as.array.count);
            for (size_t i = 0; i < required->as.array.count && !failed; i++) {
                const CoreJsonValue *v = required->as.array.items[i];
                if (members(v, LIBRARY_REQUIREMENT_MEMBERS, "a requirement")) {
                    r[i].when = text(v, "when", true);
                    r[i].why = text(v, "why", true);
                }
                if (!failed && strstr(r[i].when, "trait:") != NULL) {
                    fail(v, "a library's requirement is of settings, not of traits");
                }
            }
            out->requirements = r;
            out->requirementCount = (int)required->as.array.count;
        }
        out->traits = strings(b, "traits");
        out->sources = strings(b, "sources");
    }

    IDELibrary *library(const CoreJsonValue *root)
    {
        const CoreJsonValue *builds;
        IDELibrary          *lib = CORE_ARENA_NEW(&arena, IDELibrary);
        IDELibraryBuild     *list;
        if (!members(root, LIBRARY_MEMBERS, "a library")) {
            return NULL;
        }
        lib->tool = toolOf(root, true);
        lib->id = lib->tool->id;
        lib->name = lib->tool->name;
        lib->order = lib->tool->order;
        lib->needs = strings(root, "needs");
        lib->includes = strings(root, "includes");
        lib->sources = text(root, "sources", false);
        builds = core_json_object_get(root, "builds");
        if (!failed && (builds == NULL || builds->type != CORE_JSON_OBJECT ||
                        builds->as.object.count == 0)) {
            fail(builds ? builds : root, "\"builds\" must say its build for each toolchain");
        }
        if (failed) {
            return NULL;
        }
        list = CORE_ARENA_NEW_ARRAY(&arena, IDELibraryBuild, builds->as.object.count);
        for (size_t i = 0; i < builds->as.object.count && !failed; i++) {
            build(builds->as.object.members[i].value, copy(builds->as.object.members[i].key),
                  &list[i]);
        }
        lib->builds = list;
        lib->buildCount = (int)builds->as.object.count;
        return failed ? NULL : lib;
    }

    /* "tools/openwatcom": what owns a file's settings. */
    const char *ownerOf(const char *kind, const char *id)
    {
        CoreStrBuf  text;
        const char *out;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%s/%s", kind, id ? id : "");
        out = copy(core_strbuf_view(&text));
        core_strbuf_fini(&text);
        return out;
    }
};

/* ---- The catalog ------------------------------------------------------------------- */

static IDECatalog *g_instance = NULL;     /* the process' (see the header) */
static IDECatalog *g_loaded = NULL;       /* the one read from the program's directories */

IDECatalog::IDECatalog()
{
    core_arena_init(&_arena, 0);
    core_array_init(&_tools, sizeof(IDEToolInfo *));
    core_array_init(&_toolchains, sizeof(IDEToolchain *));
    core_array_init(&_libraries, sizeof(IDELibrary *));
    core_array_init(&_settings, sizeof(IDESettingInfo *));
    core_array_init(&_owners, sizeof(const char *));
}

IDECatalog::~IDECatalog()
{
    if (g_instance == this) {
        g_instance = NULL;
    }
    core_array_fini(&_tools);
    core_array_fini(&_toolchains);
    core_array_fini(&_libraries);
    core_array_fini(&_settings);
    core_array_fini(&_owners);
    core_arena_fini(&_arena);
}

void IDECatalog::clear()
{
    core_array_clear(&_tools);
    core_array_clear(&_toolchains);
    core_array_clear(&_libraries);
    core_array_clear(&_settings);
    core_array_clear(&_owners);
    core_arena_reset(&_arena);
    _problems.clear();
}

const IDEToolInfo &IDECatalog::tool(int index) const
{
    return **CORE_ARRAY_AT(&_tools, IDEToolInfo *, (size_t)index);
}

const IDEToolchain &IDECatalog::toolchain(int index) const
{
    return **CORE_ARRAY_AT(&_toolchains, IDEToolchain *, (size_t)index);
}

const IDELibrary &IDECatalog::library(int index) const
{
    return **CORE_ARRAY_AT(&_libraries, IDELibrary *, (size_t)index);
}

const IDESettingInfo &IDECatalog::setting(int index) const
{
    return **CORE_ARRAY_AT(&_settings, IDESettingInfo *, (size_t)index);
}

/* The id of an entry of `list` (they all start with their id: IDEToolInfo, IDEToolchain,
 * IDELibrary). */
static const char *idAt(const CoreArray *list, size_t i)
{
    return **CORE_ARRAY_AT(list, const char *const *, i);
}

bool IDECatalog::has(const CoreArray *list, const char *id) const
{
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(idAt(list, i), id) == 0) {
            return true;
        }
    }
    return false;
}

void IDECatalog::drop(CoreArray *list, const char *id)
{
    for (size_t i = list->count; i-- > 0;) {
        if (strcmp(idAt(list, i), id) == 0) {
            core_array_remove(list, i);
        }
    }
}

void IDECatalog::dropSettings(const char *owner, size_t before)
{
    for (size_t i = before; i-- > 0;) {
        if (strcmp(*CORE_ARRAY_AT(&_owners, const char *, i), owner) == 0) {
            core_array_remove(&_settings, i);
            core_array_remove(&_owners, i);
        }
    }
}

static bool addName(const char *name, bool isDir, void *user)
{
    if (!isDir && core_str_ends_with(core_str_from_cstr(name), CORE_STR_LIT(".json"))) {
        ((UIStringList *)user)->add(name);
    }
    return true;
}

static int compareNames(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

void IDECatalog::loadFolder(const char *dir, const char *kind, bool user)
{
    UIStringList names;
    CoreStrBuf   folder, path, templates;
    const char **sorted;
    core_strbuf_init(&folder);
    core_strbuf_init(&path);
    core_strbuf_init(&templates);
    core_strbuf_append_cstr(&folder, dir);
    core_path_append(&folder, core_str_from_cstr(kind));
    core_strbuf_append_cstr(&templates, dir);
    core_path_append(&templates, core_str_from_cstr(TEMPLATES));
    plat_dir_list(core_strbuf_cstr(&folder), addName, &names, NULL);   /* none: nothing */
    sorted = (const char **)core_alloc(sizeof(char *) * (size_t)(names.count() + 1));
    for (int i = 0; i < names.count(); i++) {
        sorted[i] = names.at(i).cStr();
    }
    qsort(sorted, (size_t)names.count(), sizeof(char *), compareNames);
    for (int i = 0; i < names.count(); i++) {
        core_strbuf_clear(&path);
        core_strbuf_append_str(&path, core_strbuf_view(&folder));
        core_path_append(&path, core_str_from_cstr(sorted[i]));
        loadFile(core_strbuf_cstr(&path), core_strbuf_cstr(&templates), kind, user);
    }
    core_free(sorted);
    core_strbuf_fini(&folder);
    core_strbuf_fini(&path);
    core_strbuf_fini(&templates);
}

void IDECatalog::loadFile(const char *path, const char *templates, const char *kind, bool user)
{
    AppConfigSpec        spec;
    CoreArena            json;
    CoreError            why;
    const CoreJsonValue *root = NULL;
    CoreArray            toolchains;
    Reader               r(*this, path, templates);
    CoreArenaMark        mark = core_arena_mark(&_arena);
    size_t               settingsBefore = _settings.count;
    const char          *id;

    memset(&spec, 0, sizeof spec);
    spec.path = path;
    spec.current_format = FORMAT;
    spec.keep_invalid = true;   /* RIDE51's or the user's: never moved */
    core_arena_init(&json, 0);
    core_array_init(&toolchains, sizeof(IDEToolchain *));
    core_error_clear(&why);
    if (app_config_load(&spec, &json, &root, &why) != APP_CONFIG_LOADED) {
        CoreStrBuf line;
        core_strbuf_init(&line);
        core_strbuf_append_fmt(&line, "%s: %s", path, why.message);
        _problems.add(core_strbuf_cstr(&line));
        core_strbuf_fini(&line);
        core_arena_fini(&json);
        core_array_fini(&toolchains);
        return;
    }
    r.checkFormat(root);
    id = r.failed ? NULL : r.text(root, "id", true);
    if (id != NULL && !user &&
        has(strcmp(kind, TOOLCHAINS) == 0 ? &_toolchains : &_tools, id)) {   /* one each */
        r.fail(core_json_object_get(root, "id"), "the id \"%s\" is another file's already", id);
    }
    if (r.failed) {
        id = NULL;
    }
    if (id != NULL && strcmp(kind, TOOLS) == 0 && r.members(root, TOOL_MEMBERS, "a tool")) {
        IDEToolInfo *tool = r.toolOf(root, false);
        if (!r.failed) {
            r.settings(root, r.ownerOf(TOOLS, id), tool->platforms);
        }
        if (!r.failed) {
            if (user) {   /* a tool or a library of RIDE51's with its id */
                drop(&_tools, id);
                drop(&_libraries, id);
                dropSettings(r.ownerOf(TOOLS, id), settingsBefore);
            }
            core_array_append(&_tools, &tool);
        }
    } else if (id != NULL && strcmp(kind, LIBRARIES) == 0) {
        IDELibrary *lib = r.library(root);
        if (!r.failed) {
            if (user) {
                drop(&_libraries, id);
                drop(&_tools, id);
            }
            core_array_append(&_libraries, &lib);
            core_array_append(&_tools, &lib->tool);
        }
    } else if (id != NULL && strcmp(kind, TOOLCHAINS) == 0) {
        r.toolchain(root, &toolchains);
        if (!r.failed) {
            if (user) {
                drop(&_toolchains, id);
                dropSettings(r.ownerOf(TOOLCHAINS, id), settingsBefore);
            }
            for (size_t i = 0; i < toolchains.count; i++) {
                core_array_append(&_toolchains, CORE_ARRAY_AT(&toolchains, IDEToolchain *, i));
            }
        }
    }
    if (r.failed) {   /* left out: what it added goes */
        core_array_resize(&_settings, settingsBefore);
        core_array_resize(&_owners, settingsBefore);
        core_arena_reset_to_mark(&_arena, mark);
    }
    core_array_fini(&toolchains);
    core_arena_fini(&json);
}

/* Whether `key` is a setting of the IDE's or of `catalog`. */
static bool knownSetting(const IDECatalog &catalog, const char *key)
{
    if (IDESettingsSchema::findBuiltIn(key) != NULL) {
        return true;
    }
    for (int i = 0; i < catalog.settingCount(); i++) {
        if (strcmp(catalog.setting(i).key, key) == 0) {
            return true;
        }
    }
    return false;
}

/* Why `when` cannot be read ("" if it can): each condition is setting=value of a known
 * setting, or [!]trait:name. */
static void checkWhen(const IDECatalog &catalog, const char *when, CoreStrBuf *why)
{
    for (const char *p = when; p && *p;) {
        size_t      n = strcspn(p, " ");
        const char *equals = (const char *)memchr(p, '=', n);
        UIString    term(p, n);
        bool        trait = strncmp(term.cStr() + (term.cStr()[0] == '!'), "trait:", 6) == 0;
        if (n > 0 && !trait) {
            UIString key(p, equals ? (size_t)(equals - p) : n);
            if (equals == NULL || equals == p || (size_t)(equals - p) + 1 >= n) {
                core_strbuf_append_fmt(why, "\"%s\" is not setting=value", term.cStr());
                return;
            }
            if (!knownSetting(catalog, key.cStr())) {
                core_strbuf_append_fmt(why, "no setting \"%s\"", key.cStr());
                return;
            }
        }
        p += n + (p[n] == ' ');
    }
}

/* Why the rows of `rows` cannot be used ("" if they can). */
static void checkRows(const IDECatalog &catalog, const IDEToolchainOption *rows,
                      CoreStrBuf *why)
{
    for (const IDEToolchainOption *row = rows; row && row->setting && why->len == 0; row++) {
        if (row->setting[0] != '$' && !knownSetting(catalog, row->setting)) {
            core_strbuf_append_fmt(why, "no setting \"%s\"", row->setting);
        }
        checkWhen(catalog, row->when, why);
    }
}

/* Why profile `t` cannot be used ("" if it can): its tools, its settings. */
static void checkProfile(const IDECatalog &catalog, const IDEToolchain &t, CoreStrBuf *why)
{
    for (int s = 0; s < t.stepCount && why->len == 0; s++) {
        const IDEToolchainStep &step = t.steps[s];
        bool                    found = false;
        for (int i = 0; i < catalog.toolCount(); i++) {
            found = found || (strcmp(catalog.tool(i).id, step.tool) == 0 &&
                              !catalog.tool(i).library);
        }
        if (!found) {
            core_strbuf_append_fmt(why, "no tool \"%s\"", step.tool);
            break;
        }
        for (int i = 0; step.dependencies == IDE_DEPENDENCIES_SCAN && i < catalog.toolCount();
             i++) {
            if (strcmp(catalog.tool(i).id, step.tool) == 0 && catalog.tool(i).includes == NULL) {
                core_strbuf_append_fmt(why, "a step reads its sources' includes, but %s's file "
                                            "has no \"includeDirectives\"",
                                       step.tool);
            }
        }
        checkWhen(catalog, step.when, why);
        checkRows(catalog, step.options, why);
        checkRows(catalog, step.after, why);
        checkRows(catalog, step.list ? step.list->after : NULL, why);
        checkRows(catalog, step.runtime, why);
    }
    for (const IDEToolchainRequirement *r = t.requirements; r && r->setting && why->len == 0;
         r++) {
        if (!knownSetting(catalog, r->setting) || !knownSetting(catalog, r->needs)) {
            core_strbuf_append_fmt(why, "a requirement names no setting (%s, %s)", r->setting,
                                   r->needs);
        }
    }
    for (int c = 0; c < t.conversionCount && why->len == 0; c++) {
        if (!knownSetting(catalog, t.conversions[c].setting)) {
            core_strbuf_append_fmt(why, "a conversion names no setting \"%s\"",
                                   t.conversions[c].setting);
        }
    }
}

/* Profiles whose tools or settings are not there are left out; settings defined twice. */
void IDECatalog::resolve()
{
    CoreStrBuf why;
    core_strbuf_init(&why);
    for (size_t i = 0; i < _settings.count; i++) {
        for (size_t j = 0; j < i; j++) {
            if (strcmp(setting((int)i).key, setting((int)j).key) == 0) {
                core_strbuf_clear(&why);
                core_strbuf_append_fmt(&why, "%s: the setting \"%s\" is %s's already",
                                       *CORE_ARRAY_AT(&_owners, const char *, i),
                                       setting((int)i).key,
                                       *CORE_ARRAY_AT(&_owners, const char *, j));
                _problems.add(core_strbuf_cstr(&why));
                core_array_remove(&_settings, i);
                core_array_remove(&_owners, i);
                i--;
                break;
            }
        }
    }
    for (size_t i = _libraries.count; i-- > 0;) {   /* their builds' requirements */
        const IDELibrary &l = library((int)i);
        core_strbuf_clear(&why);
        for (int b = 0; b < l.buildCount && why.len == 0; b++) {
            for (int r = 0; r < l.builds[b].requirementCount && why.len == 0; r++) {
                checkWhen(*this, l.builds[b].requirements[r].when, &why);
            }
        }
        if (why.len > 0) {
            CoreStrBuf line;
            core_strbuf_init(&line);
            core_strbuf_append_fmt(&line, "libraries/%s: %s; left out", l.id,
                                   core_strbuf_cstr(&why));
            _problems.add(core_strbuf_cstr(&line));
            core_strbuf_fini(&line);
            drop(&_tools, l.id);
            core_array_remove(&_libraries, i);
        }
    }
    for (size_t i = _toolchains.count; i-- > 0;) {
        const IDEToolchain &t = toolchain((int)i);
        core_strbuf_clear(&why);
        checkProfile(*this, t, &why);
        if (why.len > 0) {
            CoreStrBuf line;
            core_strbuf_init(&line);
            core_strbuf_append_fmt(&line, "toolchains/%s (%s): %s; left out", t.id, t.platform,
                                   core_strbuf_cstr(&why));
            _problems.add(core_strbuf_cstr(&line));
            core_strbuf_fini(&line);
            core_array_remove(&_toolchains, i);
        }
    }
    core_strbuf_fini(&why);
}

/* The order of the lists: the files' `order`, then their ids. */
static int compareTools(const void *a, const void *b)
{
    const IDEToolInfo *x = *(const IDEToolInfo *const *)a, *y = *(const IDEToolInfo *const *)b;
    return x->order != y->order ? (x->order < y->order ? -1 : 1) : strcmp(x->id, y->id);
}

static int compareToolchains(const void *a, const void *b)
{
    const IDEToolchain *x = *(const IDEToolchain *const *)a;
    const IDEToolchain *y = *(const IDEToolchain *const *)b;
    return x->order != y->order ? (x->order < y->order ? -1 : 1) : strcmp(x->id, y->id);
}

static int compareLibraries(const void *a, const void *b)
{
    const IDELibrary *x = *(const IDELibrary *const *)a, *y = *(const IDELibrary *const *)b;
    return x->order != y->order ? (x->order < y->order ? -1 : 1) : strcmp(x->id, y->id);
}

/* A stable sort (insertion: the lists are short), so a toolchain's profiles keep their file's
 * order. */
static void sortList(CoreArray *list, int (*compare)(const void *, const void *))
{
    void **items = (void **)list->data;
    for (size_t i = 1; i < list->count; i++) {
        void  *item = items[i];
        size_t j = i;
        while (j > 0 && compare(&items[j - 1], &item) > 0) {
            items[j] = items[j - 1];
            j--;
        }
        items[j] = item;
    }
}

void IDECatalog::sort()
{
    sortList(&_tools, compareTools);
    sortList(&_toolchains, compareToolchains);
    sortList(&_libraries, compareLibraries);
}

void IDECatalog::load(const char *dir, const char *userDir)
{
    static const char *const KINDS[] = { TOOLS, LIBRARIES, TOOLCHAINS };
    clear();
    for (size_t k = 0; k < CORE_ARRAY_COUNT(KINDS); k++) {
        loadFolder(dir, KINDS[k], false);
    }
    for (size_t k = 0; userDir != NULL && k < CORE_ARRAY_COUNT(KINDS); k++) {
        loadFolder(userDir, KINDS[k], true);
    }
    sort();
    resolve();
}

void IDECatalog::loadProgram()
{
    CoreStrBuf dir, user;
    core_strbuf_init(&dir);
    core_strbuf_init(&user);
    app_dir(APP_DIR_DATA, NULL, &dir, NULL);
    core_path_append(&dir, CORE_STR_LIT("catalog"));
    app_dir(APP_DIR_CONFIG, "ride51", &user, NULL);
    core_path_append(&user, CORE_STR_LIT("catalog"));
    load(core_strbuf_cstr(&dir), core_strbuf_cstr(&user));
    for (int i = 0; i < _problems.count(); i++) {
        core_log_warn("catalog", "%s", _problems.at(i).cStr());
    }
    core_strbuf_fini(&dir);
    core_strbuf_fini(&user);
}

const IDECatalog &IDECatalog::instance()
{
    if (g_instance == NULL) {
        if (g_loaded == NULL) {
            g_loaded = new IDECatalog;   /* the process' own, for as long as it runs */
            g_loaded->loadProgram();
        }
        g_instance = g_loaded;
    }
    return *g_instance;
}

void IDECatalog::setInstance(IDECatalog *catalog)
{
    g_instance = catalog;
}
