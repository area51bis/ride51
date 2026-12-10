#include "ide/build/IDELibraries.h"

#include "ide/build/IDEToolchains.h"
#include "ide/tools/IDECatalog.h"

#include <string.h>

static const char LIBRARIES[] = "build.libraries";
/* What follows a library's id in an item for its builds. */
static const char *const VARIANT_NAMES[IDE_LIBRARY_VARIANT_COUNT] = { "release", "debug" };

int IDELibraries::count()
{
    return IDECatalog::instance().libraryCount();
}

const IDELibrary &IDELibraries::at(int index)
{
    CORE_ASSERT(index >= 0 && index < count());
    return IDECatalog::instance().library(index);
}

const IDELibrary *IDELibraries::find(const char *id)
{
    for (int i = 0; i < count(); i++) {
        if (strcmp(at(i).id, id) == 0) {
            return &at(i);
        }
    }
    return NULL;
}

const IDELibrary *IDELibraries::ofItem(const char *item, IDELibraryVariant *variant, bool *bad)
{
    const char       *colon = strchr(item, ':');
    UIString          id(item, colon ? (size_t)(colon - item) : strlen(item));
    const IDELibrary *library = find(id.cStr());
    *variant = IDE_LIBRARY_RELEASE;
    *bad = false;
    if (library == NULL || colon == NULL) {
        return library;
    }
    for (int v = 0; v < IDE_LIBRARY_VARIANT_COUNT; v++) {
        if (strcmp(colon + 1, VARIANT_NAMES[v]) == 0) {
            *variant = (IDELibraryVariant)v;
            return library;
        }
    }
    *bad = true;
    return NULL;
}

const IDELibraryBuild *IDELibraries::buildFor(const IDELibrary &library, const char *toolchain)
{
    for (int i = 0; i < library.buildCount; i++) {
        if (strcmp(library.builds[i].toolchain, toolchain) == 0) {
            return &library.builds[i];
        }
    }
    return NULL;
}

/* Adds `problem` to `problems` (if any) once. */
static void tell(UIStringList *problems, const char *problem)
{
    if (problems != NULL && problems->find(problem) < 0) {
        problems->add(problem);
    }
}

/* The names of the toolchains of `platform` `library` is built for, in the catalog's order:
 * "Open Watcom C/C++, DJGPP (GCC)". */
static void builtFor(const IDELibrary &library, const char *platform, CoreStrBuf *out)
{
    for (int i = 0; i < IDEToolchains::count(); i++) {
        const IDEToolchain &t = IDEToolchains::at(i);
        if (strcmp(t.platform, platform) == 0 && IDELibraries::buildFor(library, t.id) != NULL) {
            core_strbuf_append_fmt(out, "%s%s", out->len > 0 ? ", " : "", t.name);
        }
    }
}

/* Whether `library` can be linked by `config`'s toolchain; why not in `problems`. */
static const IDELibraryBuild *usableBuild(const IDELibrary &library,
                                          const IDEResolvedConfig &config,
                                          UIStringList *problems)
{
    const char            *toolchainId = config.string("toolchain");
    const IDEToolchain    *toolchain = IDEToolchains::find(config.platform(), toolchainId);
    const IDELibraryBuild *build = IDELibraries::buildFor(library, toolchainId);
    CoreStrBuf             why;
    core_strbuf_init(&why);
    if (!IDEToolchains::inList(library.tool->platforms, config.platform())) {
        core_strbuf_append_fmt(&why, "%s is a library for %s, not for %s", library.name,
                               IDEToolchains::platformName(library.tool->platforms),
                               IDEToolchains::platformName(config.platform()));
        build = NULL;
    } else if (build == NULL) {
        CoreStrBuf names;
        core_strbuf_init(&names);
        builtFor(library, config.platform(), &names);
        core_strbuf_append_fmt(&why, "%s is not built for %s: choose %s", library.name,
                               toolchain ? toolchain->name : toolchainId,
                               names.len > 0 ? core_strbuf_cstr(&names) : "another toolchain");
        core_strbuf_fini(&names);
    } else {
        for (int r = 0; r < build->requirementCount && why.len == 0; r++) {
            if (!IDEToolchains::holds(build->requirements[r].when, &config)) {
                core_strbuf_append_cstr(&why, build->requirements[r].why);
            }
        }
        build = why.len > 0 ? NULL : build;
    }
    if (why.len > 0) {
        tell(problems, core_strbuf_cstr(&why));
    }
    core_strbuf_fini(&why);
    return build;
}

/* Adds `library` (`variant`) to `out` (`*n` of `max`) unless it is there or cannot be
 * linked (why in `problems`); true if it is there. */
static bool addChosen(const IDELibrary &library, IDELibraryVariant variant,
                      const IDEResolvedConfig &config, IDEChosenLibrary *out, int *n, int max,
                      UIStringList *problems)
{
    const IDELibraryBuild *build;
    for (int i = 0; i < *n; i++) {
        if (out[i].library == &library) {
            return true;
        }
    }
    build = usableBuild(library, config, problems);
    if (build == NULL || *n >= max) {
        return false;
    }
    out[*n].library = &library;
    out[*n].build = build;
    out[*n].variant = variant;
    (*n)++;
    return true;
}

int IDELibraries::choose(const IDEResolvedConfig &config, IDEChosenLibrary *out, int max,
                         UIStringList *problems)
{
    UIStringList     items;
    IDEChosenLibrary chosen[IDE_LIBRARIES_MAX];
    int              n = 0, sorted = 0;
    if (config.value(LIBRARIES) == NULL) {
        return 0;
    }
    config.list(LIBRARIES, &items);
    for (int i = 0; i < items.count(); i++) {   /* the project's, with their builds */
        IDELibraryVariant variant;
        bool              bad;
        const IDELibrary *library = ofItem(items.at(i).cStr(), &variant, &bad);
        if (bad) {
            CoreStrBuf why;
            core_strbuf_init(&why);
            core_strbuf_append_fmt(&why, "%s: a library's build is \"release\" or \"debug\"",
                                   items.at(i).cStr());
            tell(problems, core_strbuf_cstr(&why));
            core_strbuf_fini(&why);
        } else if (library != NULL) {
            addChosen(*library, variant, config, chosen, &n, IDE_LIBRARIES_MAX, problems);
        }
    }
    for (int i = 0; i < n; i++) {   /* and what they need (n grows: what those need too) */
        for (const char *const *need = chosen[i].library->needs; need && *need; need++) {
            const IDELibrary *needed = find(*need);
            if (needed == NULL) {
                CoreStrBuf why;
                core_strbuf_init(&why);
                core_strbuf_append_fmt(&why, "%s needs %s, which the catalog has not",
                                       chosen[i].library->name, *need);
                tell(problems, core_strbuf_cstr(&why));
                core_strbuf_fini(&why);
            } else {
                addChosen(*needed, IDE_LIBRARY_RELEASE, config, chosen, &n, IDE_LIBRARIES_MAX,
                          problems);
            }
        }
    }
    for (int c = 0; c < count(); c++) {   /* in the catalog's order */
        for (int i = 0; i < n; i++) {
            if (chosen[i].library == &at(c) && sorted < max) {
                out[sorted++] = chosen[i];
            }
        }
    }
    return sorted;
}

/* Whether `a` needs `b`, itself or through others. */
static bool needs(const IDELibrary &a, const IDELibrary &b, int depth)
{
    for (const char *const *need = a.needs; need && *need && depth < IDE_LIBRARIES_MAX; need++) {
        const IDELibrary *needed = IDELibraries::find(*need);
        if (needed == &b || (needed != NULL && needs(*needed, b, depth + 1))) {
            return true;
        }
    }
    return false;
}

/* How far below the libraries that need none `in[index]` is: 0 if none of `in` needs it, else
 * one more than the deepest that does. */
static int level(const IDEChosenLibrary *in, int count, int index, int depth)
{
    int deepest = -1;
    for (int j = 0; j < count && depth < IDE_LIBRARIES_MAX; j++) {
        if (j != index && needs(*in[j].library, *in[index].library, 0)) {
            int l = level(in, count, j, depth + 1);
            deepest = l > deepest ? l : deepest;
        }
    }
    return deepest + 1;
}

void IDELibraries::linkOrder(const IDEChosenLibrary *in, int count, IDEChosenLibrary *out)
{
    int levels[IDE_LIBRARIES_MAX], n = 0;
    for (int i = 0; i < count; i++) {
        levels[i] = level(in, count, i, 0);
    }
    for (int l = 0; n < count; l++) {   /* by level, each in the catalog's order */
        for (int i = 0; i < count; i++) {
            if (levels[i] == l) {
                out[n++] = in[i];
            }
        }
    }
}

bool IDELibraries::hasTrait(const IDEResolvedConfig &config, const char *trait)
{
    IDEChosenLibrary chosen[IDE_LIBRARIES_MAX];
    int              n = choose(config, chosen, IDE_LIBRARIES_MAX, NULL);
    for (int i = 0; i < n; i++) {
        for (const char *const *t = chosen[i].build->traits; t && *t; t++) {
            if (strcmp(*t, trait) == 0) {
                return true;
            }
        }
    }
    return false;
}
